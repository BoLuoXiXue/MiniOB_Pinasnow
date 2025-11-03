/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

//
// Created by Wangyunlai on 2023/04/24.
//

#include "storage/trx/mvcc_trx.h"
#include "storage/db/db.h"
#include "storage/field/field.h"
#include "storage/trx/mvcc_trx_log.h"
#include "common/lang/algorithm.h"

MvccTrxKit::~MvccTrxKit()
{
  vector<Trx *> tmp_trxes;
  tmp_trxes.swap(trxes_);

  for (Trx *trx : tmp_trxes) {
    delete trx;
  }
}

RC MvccTrxKit::init()
{
  // 事务使用一些特殊的字段，放到每行记录中，表示行记录的可见性。
  fields_ = vector<FieldMeta>{
      // field_id in trx fields is invisible.
      FieldMeta("__trx_xid_begin", AttrType::INTS, 0 /*attr_offset*/, 4 /*attr_len*/, false /*visible*/, -1/*field_id*/),
      FieldMeta("__trx_xid_end", AttrType::INTS, 0 /*attr_offset*/, 4 /*attr_len*/, false /*visible*/, -2/*field_id*/)};

  LOG_INFO("init mvcc trx kit done.");
  return RC::SUCCESS;
}

const vector<FieldMeta> *MvccTrxKit::trx_fields() const { return &fields_; }

int32_t MvccTrxKit::next_trx_id() { return ++current_trx_id_; }

int32_t MvccTrxKit::max_trx_id() const { return numeric_limits<int32_t>::max(); }

Trx *MvccTrxKit::create_trx(LogHandler &log_handler)
{
  Trx *trx = new MvccTrx(*this, log_handler);
  if (trx != nullptr) {
    lock_.lock();
    trxes_.push_back(trx);
    lock_.unlock();
  }
  return trx;
}

Trx *MvccTrxKit::create_trx(LogHandler &log_handler, int32_t trx_id)
{
  Trx *trx = new MvccTrx(*this, log_handler, trx_id);
  if (trx != nullptr) {
    lock_.lock();
    trxes_.push_back(trx);
    if (current_trx_id_ < trx_id) {
      current_trx_id_ = trx_id;
    }
    lock_.unlock();
  }
  return trx;
}

void MvccTrxKit::destroy_trx(Trx *trx)
{
  lock_.lock();
  for (auto iter = trxes_.begin(), itend = trxes_.end(); iter != itend; ++iter) {
    if (*iter == trx) {
      trxes_.erase(iter);
      break;
    }
  }
  lock_.unlock();

  delete trx;
}

void MvccTrxKit::all_trxes(vector<Trx *> &trxes)
{
  lock_.lock();
  trxes = trxes_;
  lock_.unlock();
}

LogReplayer *MvccTrxKit::create_log_replayer(Db &db, LogHandler &log_handler)
{
  return new MvccTrxLogReplayer(db, *this, log_handler);
}

////////////////////////////////////////////////////////////////////////////////

MvccTrx::MvccTrx(MvccTrxKit &kit, LogHandler &log_handler) : Trx(TrxKit::Type::MVCC), trx_kit_(kit), log_handler_(log_handler)
{}

MvccTrx::MvccTrx(MvccTrxKit &kit, LogHandler &log_handler, int32_t trx_id) 
  : Trx(TrxKit::Type::MVCC), trx_kit_(kit), log_handler_(log_handler), trx_id_(trx_id)
{
  started_    = true;
  recovering_ = true;
}

MvccTrx::~MvccTrx() {}

RC MvccTrx::insert_record(Table *table, Record &record)
{
  Field begin_field;
  Field end_field;
  trx_fields(table, begin_field, end_field);

  // 1. 设置 MVCC 字段 (begin_xid 设为负的 trx_id)
  begin_field.set_int(record, -trx_id_);
  end_field.set_int(record, trx_kit_.max_trx_id());

  // 2. 物理插入 (table->insert_record 会调用 HeapTableEngine::insert_record)
  //   
  RC rc = table->insert_record(record);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to insert record into table. rc=%s", strrc(rc));
    return rc;
  }

  // 3. 记录事务日志 (用于 REDO)
  rc = log_handler_.insert_record(trx_id_, table, record.rid());
  ASSERT(rc == RC::SUCCESS, "failed to append insert record log. trx id=%d, table id=%d, rid=%s, record len=%d, rc=%s",
         trx_id_, table->table_id(), record.rid().to_string().c_str(), record.len(), strrc(rc));

  // 4. 存储操作 (用于 ROLLBACK)
  //    使用新的 Operation 构造函数，存储完整记录的拷贝
  operations_.push_back(Operation(Operation::Type::INSERT, table, record));
  return rc;
}

RC MvccTrx::delete_record(Table *table, Record &record)
{
  Field begin_field;
  Field end_field;
  trx_fields(table, begin_field, end_field);

  RC delete_result = RC::SUCCESS;

  // 我们必须在修改它之前，获取并存储旧记录的*完整拷贝*，用于回滚。
  Record old_record_copy;
  RC rc_get = table->get_record(record.rid(), old_record_copy);
  if (rc_get != RC::SUCCESS) {
      LOG_WARN("failed to get record before deleting. rid=%s, rc=%s", 
               record.rid().to_string().c_str(), strrc(rc_get));
      return rc_get;
  }

  // 1. 访问页面并*原地*更新 end_xid (逻辑删除)
  RC rc = table->visit_record(record.rid(), [this, table, &delete_result, &end_field](Record &inplace_record) -> bool {
    // 检查可见性
    RC rc_visit = this->visit_record(table, inplace_record, ReadWriteMode::READ_WRITE);
    if (OB_FAIL(rc_visit)) {
      delete_result = rc_visit;
      return false; // 停止 visit
    }

    // 标记为逻辑删除 (end_xid 设为负的 trx_id)
    end_field.set_int(inplace_record, -trx_id_);
    return true; // 标记为已更新
  });

  if (OB_FAIL(rc)) {
    LOG_WARN("failed to visit record for logical delete. rc=%s", strrc(rc));
    return rc;
  }

  if (OB_FAIL(delete_result)) {
    LOG_TRACE("record is not visible for delete. rid=%s, rc=%s", record.rid().to_string().c_str(), strrc(delete_result));
    return delete_result;
  }

  // 2. 记录事务日志 (用于 REDO)
  rc = log_handler_.delete_record(trx_id_, table, record.rid());
  ASSERT(rc == RC::SUCCESS, "failed to append delete record log. trx id=%d, table id=%d, rid=%s, record len=%d, rc=%s",
      trx_id_, table->table_id(), record.rid().to_string().c_str(), record.len(), strrc(rc));

  // 3. 存储操作 (用于 ROLLBACK)
  //    使用新的 Operation 构造函数，存储 `old_record_copy`
  operations_.push_back(Operation(Operation::Type::DELETE, table, old_record_copy));

  return RC::SUCCESS;
}


RC MvccTrx::update_record(Table *table, Record &old_record, Record &new_record)
{
  // 1. 确保事务已启动
  RC rc = start_if_need();
  if (OB_FAIL(rc)) {
    return rc;
  }

  // 2. 设置新记录的 MVCC 头部字段
  Field begin_field;
  Field end_field;
  trx_fields(table, begin_field, end_field);

  begin_field.set_int(new_record, -trx_id_);
  end_field.set_int(new_record, trx_kit_.max_trx_id());

  // 3. 调用 HeapTableEngine 中 *正确* 的 "原地更新" 函数
  //    (table->update_record_with_trx)
  //    这个函数会正确处理：唯一性检查、删除旧索引、原地更新数据、插入新索引。
  rc = table->update_record_with_trx(old_record, new_record, this);
  if (rc != RC::SUCCESS) {
    LOG_WARN("Failed to execute in-place update in storage engine", "rc", strrc(rc));
    return rc;
  }

  // 4. 记录事务日志 (用于 REDO)
  //    注意: 我们不需要为 UPDATE 记录单独的 MvccTrxLog，
  //    因为存储引擎（RecordManager 和 BplusTree）已经记录了
  //    所有必要的物理/生理日志（WAL）。

  // 5. 存储操作 (用于 ROLLBACK)
  //    使用新的 Operation 构造函数，存储新旧记录的拷贝
  operations_.push_back(Operation(Operation::Type::UPDATE, table, old_record, new_record));
  
  return RC::SUCCESS;
}

RC MvccTrx::visit_record(Table *table, Record &record, ReadWriteMode mode)
{
  Field begin_field;
  Field end_field;
  trx_fields(table, begin_field, end_field);

  int32_t begin_xid = begin_field.get_int(record);
  int32_t end_xid   = end_field.get_int(record);

  RC rc = RC::SUCCESS;
  if (begin_xid > 0 && end_xid > 0) {
    if (trx_id_ >= begin_xid && trx_id_ <= end_xid) {
      rc = RC::SUCCESS;
    } else {
      LOG_TRACE("record invisible. trx id=%d, begin xid=%d, end xid=%d", trx_id_, begin_xid, end_xid);
      rc = RC::RECORD_INVISIBLE;
    }
  } else if (begin_xid < 0) {
    // begin xid 小于0说明是刚插入而且没有提交的数据
    if (-begin_xid == trx_id_) {
      rc = RC::SUCCESS;
    } else {
      LOG_TRACE("record invisible. someone is updating this record right now. trx id=%d, begin xid=%d, end xid=%d",
                trx_id_, begin_xid, end_xid);
      rc = RC::RECORD_INVISIBLE;
    }
  } else if (end_xid < 0) {
    // end xid 小于0 说明是正在删除但是还没有提交的数据
    if (mode == ReadWriteMode::READ_ONLY) {
      // 如果 -end_xid 就是当前事务的事务号，说明是当前事务删除的
      if (-end_xid != trx_id_) {
        rc = RC::SUCCESS;
      } else {
        LOG_TRACE("record invisible. self has deleted this record. trx id=%d, begin xid=%d, end xid=%d",
                  trx_id_, begin_xid, end_xid);
        rc = RC::RECORD_INVISIBLE;
      }
    } else {
      // 如果当前想要修改此条数据，并且不是当前事务删除的，简单的报错
      // 这是事务并发处理的一种方式，非常简单粗暴。其它的并发处理方法，可以等待，或者让客户端重试
      // 或者等事务结束后，再检测修改的数据是否有冲突
      if (-end_xid != trx_id_) {
        LOG_TRACE("concurrency conflit. someone is deleting this record right now. trx id=%d, begin xid=%d, end xid=%d",
                  trx_id_, begin_xid, end_xid);
        rc = RC::LOCKED_CONCURRENCY_CONFLICT;
      } else {
        LOG_TRACE("record invisible. self has deleted this record. trx id=%d, begin xid=%d, end xid=%d",
                  trx_id_, begin_xid, end_xid);
        rc = RC::RECORD_INVISIBLE;
      }
    }
  }
  return rc;
}

/**
 * @brief 获取指定表上的事务使用的字段
 *
 * @param table 指定的表
 * @param begin_xid_field 返回处理begin_xid的字段
 * @param end_xid_field   返回处理end_xid的字段
 */
void MvccTrx::trx_fields(Table *table, Field &begin_xid_field, Field &end_xid_field) const
{
  const TableMeta      &table_meta = table->table_meta();
  span<const FieldMeta> trx_fields = table_meta.trx_fields();
  ASSERT(trx_fields.size() >= 2, "invalid trx fields number. %d", trx_fields.size());

  begin_xid_field.set_table(table);
  begin_xid_field.set_field(&trx_fields[0]);
  end_xid_field.set_table(table);
  end_xid_field.set_field(&trx_fields[1]);
}

RC MvccTrx::start_if_need()
{
  if (!started_) {
    ASSERT(operations_.empty(), "try to start a new trx while operations is not empty");
    trx_id_ = trx_kit_.next_trx_id();
    LOG_DEBUG("current thread change to new trx with %d", trx_id_);
    started_ = true;
  }
  return RC::SUCCESS;
}

RC MvccTrx::commit()
{
  int32_t commit_id = trx_kit_.next_trx_id();
  return commit_with_trx_id(commit_id);
}

RC MvccTrx::commit_with_trx_id(int32_t commit_xid)
{
  // TODO 原子性提交BUG：这里存在一个很大的问题，不能让其他事务一次性看到当前事务更新到的数据或同时看不到
  RC rc    = RC::SUCCESS;
  started_ = false;

  for (const Operation &operation : operations_) {
    // 在 switch 外部获取 table 和 trx 字段
    Table *table = operation.table();
    Field  begin_xid_field, end_xid_field;
    trx_fields(table, begin_xid_field, end_xid_field);

    switch (operation.type()) {
      case Operation::Type::INSERT: {
        // 从 operation.new_record() 获取 RID
        RID rid(operation.new_record().rid());

        auto record_updater = [this, &begin_xid_field, commit_xid](Record &record) -> bool {
          LOG_DEBUG("before commit insert record. trx id=%d, begin xid=%d, commit xid=%d, lbt=%s",
                    trx_id_, begin_xid_field.get_int(record), commit_xid, lbt());
          ASSERT(begin_xid_field.get_int(record) == -this->trx_id_ && (!recovering_), 
                 "got an invalid record while committing. begin xid=%d, this trx id=%d", 
                 begin_xid_field.get_int(record), trx_id_);

          begin_xid_field.set_int(record, commit_xid);
          return true;
        };

        rc = table->visit_record(rid, record_updater);
        ASSERT(rc == RC::SUCCESS, "failed to get record while committing. rid=%s, rc=%s",
               rid.to_string().c_str(), strrc(rc));
      } break;

      case Operation::Type::DELETE: {
        // 从 operation.old_record() 获取 RID
        RID rid(operation.old_record().rid());

        auto record_updater = [this, &end_xid_field, commit_xid](Record &record) -> bool {
          (void)this;
          ASSERT(end_xid_field.get_int(record) == -trx_id_, 
                 "got an invalid record while committing. end xid=%d, this trx id=%d", 
                 end_xid_field.get_int(record), trx_id_);

          end_xid_field.set_int(record, commit_xid);
          return true;
        };

        rc = table->visit_record(rid, record_updater);
        ASSERT(rc == RC::SUCCESS, "failed to get record while committing. rid=%s, rc=%s",
               rid.to_string().c_str(), strrc(rc));
      } break;

      case Operation::Type::UPDATE: {
        // 提交 UPDATE 操作等同于提交 INSERT 操作：
        // 只需将新版本的 begin_xid 从 -trx_id 改为 commit_xid
        
        // 从 operation.new_record() 获取 RID
        RID rid(operation.new_record().rid()); 

        auto record_updater = [this, &begin_xid_field, commit_xid](Record &record) -> bool {
          ASSERT(begin_xid_field.get_int(record) == -this->trx_id_ && (!recovering_), 
                 "got an invalid record while committing UPDATE. begin xid=%d, this trx id=%d",
                 begin_xid_field.get_int(record), trx_id_);
          
          begin_xid_field.set_int(record, commit_xid);
          return true;
        };

        rc = table->visit_record(rid, record_updater);
        ASSERT(rc == RC::SUCCESS, "failed to get record while committing UPDATE. rid=%s, rc=%s",
               rid.to_string().c_str(), strrc(rc));
      } break;

      default: {
        ASSERT(false, "unsupported operation. type=%d", static_cast<int>(operation.type()));
      }
    }
  }

  if (!recovering_) {
    rc = log_handler_.commit(trx_id_, commit_xid);
  }

  operations_.clear();

  LOG_TRACE("append trx commit log. trx id=%d, commit_xid=%d, rc=%s", trx_id_, commit_xid, strrc(rc));
  return rc;
}

RC MvccTrx::rollback()
{
  RC rc    = RC::SUCCESS;
  started_ = false;

  // 1. 必须反向遍历 operations_ 列表 (LIFO)
  for (auto iter = operations_.rbegin(), itend = operations_.rend(); iter != itend; ++iter) {
    const Operation &operation = *iter;
    Table *table = operation.table();
    
    switch (operation.type()) {
      
      case Operation::Type::INSERT: {
        // 回滚 INSERT：物理删除记录 (这会同时删除数据和索引)
        //
        // operation.new_record() 包含已插入记录的 RID 和数据
        rc = table->delete_record(operation.new_record());
        ASSERT(rc == RC::SUCCESS, "failed to physically delete record while rollback INSERT");
      } break;

      case Operation::Type::DELETE: {
        // 回滚 DELETE：
        // 1. 恢复数据页上的记录
        // operation.old_record() 包含被删除记录的 RID
        RID rid(operation.old_record().rid());
        Field begin_xid_field, end_xid_field;
        trx_fields(table, begin_xid_field, end_xid_field);

        auto record_updater = [this, &end_xid_field](Record &record) -> bool {
          // 恢复时，我们只关心是否是本事务加的锁
          if (recovering_ && end_xid_field.get_int(record) != -trx_id_) {
            return false; // 不是我们的锁，跳过
          }

          ASSERT(end_xid_field.get_int(record) == -trx_id_, 
                "got an invalid record while rollback. end xid=%d, this trx id=%d", 
                end_xid_field.get_int(record), trx_id_);

          end_xid_field.set_int(record, trx_kit_.max_trx_id());
          return true;
        };

        rc = table->visit_record(rid, record_updater);
        ASSERT(rc == RC::SUCCESS, "failed to get record while committing. rid=%s, rc=%s",
               rid.to_string().c_str(), strrc(rc));
      } break;

      case Operation::Type::UPDATE: {
        // 回滚 UPDATE：
        // 1. 获取新旧记录
        const Record& old_record = operation.old_record();
        const Record& new_record = operation.new_record();

        // 2. 调用 "原地更新" 函数，但方向相反
        //    (将 new_record 替换回 old_record)
        //   
        //    这个函数会处理：
        //    a. 删除 new_record 的索引
        //    b. 原地写回 old_record 的数据 (包括旧的 MVCC 头部)
        //    c. 插入 old_record 的索引
        rc = table->update_record_with_trx(new_record, old_record, this);
        ASSERT(rc == RC::SUCCESS, "failed to restore old_record while rollback UPDATE");
      } break;

      default: {
        ASSERT(false, "unsupported operation. type=%d", static_cast<int>(operation.type()));
      }
    }
  }

  operations_.clear();

  if (!recovering_) {
    rc = log_handler_.rollback(trx_id_);
  }
  LOG_TRACE("append trx rollback log. trx id=%d, rc=%s", trx_id_, strrc(rc));
  return rc;
}

RC find_table(Db *db, const LogEntry &log_entry, Table *&table)
{
  auto *trx_log_header = reinterpret_cast<const MvccTrxLogHeader *>(log_entry.data());
  switch (MvccTrxLogOperation(trx_log_header->operation_type).type()) {
    case MvccTrxLogOperation::Type::INSERT_RECORD:
    case MvccTrxLogOperation::Type::DELETE_RECORD: {
      auto *trx_log_record = reinterpret_cast<const MvccTrxRecordLogEntry *>(log_entry.data());
      table                = db->find_table(trx_log_record->table_id);
      if (nullptr == table) {
        LOG_WARN("no such table to redo. log record=%s", trx_log_record->to_string().c_str());
        return RC::SCHEMA_TABLE_NOT_EXIST;
      }
    } break;
    default: {
      // do nothing
    } break;
  }
  return RC::SUCCESS;
}

RC MvccTrx::redo(Db *db, const LogEntry &log_entry)
{
  auto *trx_log_header = reinterpret_cast<const MvccTrxLogHeader *>(log_entry.data());
  Table *table = nullptr;
  RC     rc    = find_table(db, log_entry, table);
  if (OB_FAIL(rc)) {
    return rc;
  }

  switch (MvccTrxLogOperation(trx_log_header->operation_type).type()) {
    case MvccTrxLogOperation::Type::INSERT_RECORD: {
      auto *trx_log_record = reinterpret_cast<const MvccTrxRecordLogEntry *>(log_entry.data());
      operations_.push_back(Operation(Operation::Type::INSERT, table, trx_log_record->rid));
    } break;

    case MvccTrxLogOperation::Type::DELETE_RECORD: {
      auto *trx_log_record = reinterpret_cast<const MvccTrxRecordLogEntry *>(log_entry.data());
      operations_.push_back(Operation(Operation::Type::DELETE, table, trx_log_record->rid));
    } break;

    case MvccTrxLogOperation::Type::COMMIT: {
      // auto *trx_log_record = reinterpret_cast<const MvccTrxCommitLogEntry *>(log_entry.data());
      // commit_with_trx_id(trx_log_record->commit_trx_id);
      // 遇到了提交日志，说明前面的记录都已经提交成功了
    } break;

    case MvccTrxLogOperation::Type::ROLLBACK: {
      // do nothing
      // 遇到了回滚日志，前面的回滚操作也都执行完成了
    } break;

    default: {
      ASSERT(false, "unsupported redo log. log_record=%s", log_entry.to_string().c_str());
      return RC::INTERNAL;
    } break;
  }

  return RC::SUCCESS;
}
