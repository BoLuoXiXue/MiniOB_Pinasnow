/* Copyright (c) 2021 Xie Meiyi(xiemeiyi@hust.edu.cn) and OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

//
// Created by Meiyi & Longda & Wangyunlai on 2021/5/12.
//

#include "storage/db/db.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <map>

#include "common/lang/string.h"
#include "common/log/log.h"
#include "common/os/path.h"
#include "common/global_context.h"
#include "storage/common/meta_util.h"
#include "storage/table/table.h"
#include "storage/table/table_meta.h"
#include "storage/view/view.h"
#include "storage/trx/trx.h"
#include "storage/clog/disk_log_handler.h"
#include "storage/clog/integrated_log_replayer.h"
#include "storage/record/record_scanner.h"
#include "sql/stmt/alter_table_stmt.h"

using namespace common;

Db::~Db()
{
  for (auto &iter : opened_tables_) {
    delete iter.second;
  }

  for (auto &iter : views_) {
    delete iter.second;
  }

  if (log_handler_) {
    // 停止日志并等待写入完成
    log_handler_->stop();
    log_handler_->await_termination();
    log_handler_.reset();
  }
  if (lsm_) {
    delete lsm_;
    lsm_ = nullptr;
  }
  LOG_INFO("Db has been closed: %s", name_.c_str());
}

RC Db::init(const char *name, const char *dbpath, const char *trx_kit_name, const char *log_handler_name, const char *storage_engine)
{
  RC rc = RC::SUCCESS;

  if (common::is_blank(name)) {
    LOG_ERROR("Failed to init DB, name cannot be empty");
    return RC::INVALID_ARGUMENT;
  }

  if (!filesystem::is_directory(dbpath)) {
    LOG_ERROR("Failed to init DB, path is not a directory: %s", dbpath);
    return RC::INVALID_ARGUMENT;
  }

  oceanbase::ObLsmOptions options;
  filesystem::path lsm_path = filesystem::path(dbpath) / "lsm";
  filesystem::create_directory(lsm_path);

  rc = oceanbase::ObLsm::open(options, lsm_path, &lsm_);
  if (OB_FAIL(rc)) {
    LOG_ERROR("failed to open lsm. dbpath=%s, rc=%s", dbpath, strrc(rc));
    return rc;
  }

  TrxKit *trx_kit = TrxKit::create(trx_kit_name, this);
  if (trx_kit == nullptr) {
    LOG_ERROR("Failed to create trx kit: %s", trx_kit_name);
    return RC::INVALID_ARGUMENT;
  }

  trx_kit_.reset(trx_kit);

  storage_engine_ = storage_engine;

  buffer_pool_manager_ = make_unique<BufferPoolManager>();
  auto dblwr_buffer    = make_unique<DiskDoubleWriteBuffer>(*buffer_pool_manager_);

  const char      *double_write_buffer_filename  = "dblwr.db";
  filesystem::path double_write_buffer_file_path = filesystem::path(dbpath) / double_write_buffer_filename;
  rc                                             = dblwr_buffer->open_file(double_write_buffer_file_path.c_str());
  if (OB_FAIL(rc)) {
    LOG_ERROR("Failed to open double write buffer file. file=%s, rc=%s",
              double_write_buffer_file_path.c_str(), strrc(rc));
    return rc;
  }

  rc = buffer_pool_manager_->init(std::move(dblwr_buffer));
  if (OB_FAIL(rc)) {
    LOG_ERROR("Failed to init buffer pool manager. dbpath=%s, rc=%s", dbpath, strrc(rc));
    return rc;
  }

  filesystem::path clog_path       = filesystem::path(dbpath) / "clog";
  LogHandler      *tmp_log_handler = nullptr;
  rc                               = LogHandler::create(log_handler_name, tmp_log_handler);
  if (OB_FAIL(rc)) {
    LOG_ERROR("Failed to create log handler: %s", log_handler_name);
    return rc;
  }
  log_handler_.reset(tmp_log_handler);

  rc = log_handler_->init(clog_path.c_str());
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to init log handler. dbpath=%s, rc=%s", dbpath, strrc(rc));
    return rc;
  }

  name_ = name;
  path_ = dbpath;

  // 加载数据库本身的元数据
  rc = init_meta();
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to init meta. dbpath=%s, rc=%s", dbpath, strrc(rc));
    return rc;
  }

  // 打开所有表
  // 在实际生产数据库中，直接打开所有表，可能耗时会比较长
  rc = open_all_tables();
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to open all tables. dbpath=%s, rc=%s", dbpath, strrc(rc));
    return rc;
  }

  rc = init_dblwr_buffer();
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to init dblwr buffer. rc = %s", strrc(rc));
    return rc;
  }

  // 尝试恢复数据库，重做redo日志
  rc = recover();
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to recover db. dbpath=%s, rc=%s", dbpath, strrc(rc));
    return rc;
  }

  return rc;
}

// span 内存中一段连续数据的“视图”或“引用”，不拥有数据的所有权且轻量，灵活/安全/高效地操作数据，作为函数参数可以接受 vector、C风格数组、array等多种数据结构
RC Db::create_table(const char *table_name, span<const AttrInfoSqlNode> attributes, const vector<string>& primary_keys, const StorageFormat storage_format)
{
  RC rc = RC::SUCCESS;
  // check table_name
  if (opened_tables_.count(table_name) != 0) {
    LOG_WARN("%s has been opened before.", table_name);
    return RC::SCHEMA_TABLE_EXIST;
  }

  // 文件路径可以移到Table模块
  string  table_file_path = table_meta_file(path_.c_str(), table_name);
  Table  *table           = new Table();
  int32_t table_id        = next_table_id_++;
  // 调用 Table 的 create 方法创建表
  rc = table->create(this, table_id, table_file_path.c_str(), table_name, path_.c_str(), attributes, primary_keys, storage_format,
                     get_storage_engine());
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to create table %s.", table_name);
    delete table;
    return rc;
  }

  // 设置 DB 成员：将新创建的表加入到已打开的表集合中
  opened_tables_[table_name] = table;
  LOG_INFO("Create table success. table name=%s, table_id:%d", table_name, table_id);
  return RC::SUCCESS;
}

RC Db::drop_table(const char *table_name)
{
  RC rc = RC::SUCCESS;

  // 1. 查找表是否存在
  Table *table = find_table(table_name);
  if (nullptr == table) {
    LOG_WARN("Table not found: %s", table_name);
    return RC::SCHEMA_TABLE_NOT_EXIST;
  }

  // 2. 从已打开的表中移除
  opened_tables_.erase(table_name);
  LOG_INFO("Table '%s' removed from opened list.", table_name);

  // 3. 调用 Table 自己的方法来统一删除所有物理文件
  rc = table->drop_physical_files();
  if (rc != RC::SUCCESS) {
    LOG_WARN("Failed to drop all physical files for table '%s'.", table_name);
    // 即使文件删除失败，也要继续清理内存
  }

  // 4. 释放Table对象的内存，触发析构，清理内存资源
  delete table;
  table = nullptr;

  LOG_INFO("Drop table finished for table '%s'.", table_name);
  return rc;
}

Table *Db::find_table(const char *table_name) const
{
  unordered_map<string, Table *>::const_iterator iter = opened_tables_.find(table_name);
  if (iter != opened_tables_.end()) {
    return iter->second;
  }
  return nullptr;
}

Table *Db::find_table(int32_t table_id) const
{
  for (auto pair : opened_tables_) {
    if (pair.second->table_id() == table_id) {
      return pair.second;
    }
  }
  return nullptr;
}

RC Db::create_view(const char *view_name, const vector<string> &column_names, const SelectStmt &select_sql)
{
  // 检查视图是否已存在
  if (views_.find(view_name) != views_.end()) {
    LOG_WARN("View already exists: %s", view_name);
    return RC::SCHEMA_TABLE_EXIST;
  }

  // 创建视图对象
  View *view = new View();
  RC    rc   = view->init(view_name, column_names, &select_sql, this);
  if (OB_FAIL(rc)) {
    LOG_WARN("Failed to init view: %s, rc=%s", view_name, strrc(rc));
    delete view;
    return rc;
  }

  // 保存视图
  views_[view_name] = view;
  LOG_INFO("Successfully created view: %s", view_name);
  return RC::SUCCESS;
}

RC Db::drop_view(const char *view_name)
{
  // 查找视图是否存在
  auto iter = views_.find(view_name);
  if (iter == views_.end()) {
    LOG_WARN("View not found: %s", view_name);
    return RC::SCHEMA_TABLE_NOT_EXIST;
  }

  // 获取视图对象
  View *view = iter->second;

  // 从 map 中移除
  views_.erase(iter);

  // 释放视图对象内存
  delete view;

  LOG_INFO("Successfully dropped view: %s", view_name);
  return RC::SUCCESS;
}

View *Db::find_view(const char *view_name) const
{
  auto iter = views_.find(view_name);
  if (iter != views_.end()) {
    return iter->second;
  }
  return nullptr;
}

RC Db::open_all_tables()
{
  vector<string> table_meta_files;

  int ret = list_file(path_.c_str(), TABLE_META_FILE_PATTERN, table_meta_files);
  if (ret < 0) {
    LOG_ERROR("Failed to list table meta files under %s.", path_.c_str());
    return RC::IOERR_READ;
  }

  RC rc = RC::SUCCESS;
  for (const string &filename : table_meta_files) {
    Table *table = new Table();
    rc           = table->open(this, filename.c_str(), path_.c_str());
    if (rc != RC::SUCCESS) {
      delete table;
      LOG_ERROR("Failed to open table. filename=%s", filename.c_str());
      return rc;
    }

    if (opened_tables_.count(table->name()) != 0) {
      LOG_ERROR("Duplicate table with difference file name. table=%s, the other filename=%s",
          table->name(), filename.c_str());
      // 在这里原本先删除table后调用table->name()方法，犯了use-after-free的错误
      delete table;
      return RC::INTERNAL;
    }

    if (table->table_id() >= next_table_id_) {
      next_table_id_ = table->table_id() + 1;
    }
    opened_tables_[table->name()] = table;
    LOG_INFO("Open table: %s, file: %s", table->name(), filename.c_str());
  }

  LOG_INFO("All table have been opened. num=%d", opened_tables_.size());
  return rc;
}

const char *Db::name() const { return name_.c_str(); }

void Db::all_tables(vector<string> &table_names) const
{
  for (const auto &table_item : opened_tables_) {
    table_names.emplace_back(table_item.first);
  }
}

RC Db::sync()
{
  RC rc = RC::SUCCESS;
  // 调用所有表的sync函数刷新数据到磁盘
  for (const auto &table_pair : opened_tables_) {
    Table *table = table_pair.second;
    rc           = table->sync();
    if (rc != RC::SUCCESS) {
      LOG_ERROR("Failed to flush table. table=%s.%s, rc=%d:%s", name_.c_str(), table->name(), rc, strrc(rc));
      return rc;
    }
    LOG_INFO("Successfully sync table db:%s, table:%s.", name_.c_str(), table->name());
  }

  auto dblwr_buffer = static_cast<DiskDoubleWriteBuffer *>(buffer_pool_manager_->get_dblwr_buffer());
  rc                = dblwr_buffer->flush_page();
  LOG_INFO("double write buffer flush pages ret=%s", strrc(rc));

  /*
  在sync期间，不允许有未完成的事务，也不允许开启新的事物。
  这个约束不是从程序层面处理的，而是认为的约束。
  */
  LSN current_lsn = log_handler_->current_lsn();
  rc              = log_handler_->wait_lsn(current_lsn);
  if (OB_FAIL(rc)) {
    LOG_ERROR("Failed to wait lsn. lsn=%ld, rc=%d:%s", current_lsn, rc, strrc(rc));
    return rc;
  }

  check_point_lsn_ = current_lsn;
  rc               = flush_meta();
  if (OB_FAIL(rc)) {
    LOG_ERROR("Failed to flush meta. db=%s, rc=%d:%s", name_.c_str(), rc, strrc(rc));
    return rc;
  }
  LOG_INFO("Successfully sync db. db=%s", name_.c_str());
  return rc;
}

RC Db::recover()
{
  LOG_TRACE("db recover begin. check_point_lsn=%d", check_point_lsn_);

  LogReplayer *trx_log_replayer = trx_kit_->create_log_replayer(*this, *log_handler_);
  if (trx_log_replayer == nullptr) {
    LOG_ERROR("Failed to create trx log replayer.");
    return RC::INTERNAL;
  }

  IntegratedLogReplayer log_replayer(*buffer_pool_manager_, unique_ptr<LogReplayer>(trx_log_replayer));
  RC                    rc = log_handler_->replay(log_replayer, check_point_lsn_ /*start_lsn*/);
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to replay log. rc=%s", strrc(rc));
    return rc;
  }

  rc = log_handler_->start();
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to start log handler. rc=%s", strrc(rc));
    return rc;
  }

  rc = log_replayer.on_done();
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to on_done. rc=%s", strrc(rc));
    return rc;
  }

  LOG_INFO("Successfully recover db. db=%s checkpoint_lsn=%d", name_.c_str(), check_point_lsn_);
  return rc;
}

RC Db::init_meta()
{
  filesystem::path db_meta_file_path = db_meta_file(path_.c_str(), name_.c_str());
  if (!filesystem::exists(db_meta_file_path)) {
    check_point_lsn_ = 0;
    LOG_INFO("Db meta file not exist. db=%s, file=%s", name_.c_str(), db_meta_file_path.c_str());
    return RC::SUCCESS;
  }

  RC  rc = RC::SUCCESS;
  int fd = open(db_meta_file_path.c_str(), O_RDONLY);
  if (fd < 0) {
    LOG_ERROR("Failed to open db meta file. db=%s, file=%s, errno=%s", 
              name_.c_str(), db_meta_file_path.c_str(), strerror(errno));
    return RC::IOERR_READ;
  }

  char buffer[1024];
  int  n = read(fd, buffer, sizeof(buffer));
  if (n < 0) {
    LOG_ERROR("Failed to read db meta file. db=%s, file=%s, errno=%s", 
              name_.c_str(), db_meta_file_path.c_str(), strerror(errno));
    rc = RC::IOERR_READ;
  } else {
    if (n >= static_cast<int>(sizeof(buffer))) {
      LOG_WARN("Db meta file is too large. db=%s, file=%s, buffer size=%ld", 
               name_.c_str(), db_meta_file_path.c_str(), sizeof(buffer));
      return RC::IOERR_TOO_LONG;
    }

    buffer[n]        = '\0';
    check_point_lsn_ = atoll(buffer);  // 当前元数据就这一个数字
    LOG_INFO("Successfully read db meta file. db=%s, file=%s, check_point_lsn=%ld", 
             name_.c_str(), db_meta_file_path.c_str(), check_point_lsn_);
  }
  close(fd);

  return rc;
}

RC Db::flush_meta()
{
  // 将数据库元数据刷新到磁盘
  // 先创建一个临时文件，将元数据写入临时文件
  // 然后再将临时文件修改为正式文件

  filesystem::path meta_file_path      = db_meta_file(path_.c_str(), name_.c_str());  // 正式文件名
  filesystem::path temp_meta_file_path = meta_file_path;                              // 临时文件名
  temp_meta_file_path += ".tmp";

  RC  rc = RC::SUCCESS;
  int fd = open(temp_meta_file_path.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd < 0) {
    LOG_ERROR("Failed to open db meta file. db=%s, file=%s, errno=%s", 
              name_.c_str(), temp_meta_file_path.c_str(), strerror(errno));
    return RC::IOERR_WRITE;
  }

  string buffer = to_string(check_point_lsn_);
  int    n      = write(fd, buffer.c_str(), buffer.size());
  if (n < 0) {
    LOG_ERROR("Failed to write db meta file. db=%s, file=%s, errno=%s", 
              name_.c_str(), temp_meta_file_path.c_str(), strerror(errno));
    rc = RC::IOERR_WRITE;
  } else if (n != static_cast<int>(buffer.size())) {
    LOG_ERROR("Failed to write db meta file. db=%s, file=%s, buffer size=%ld, write size=%d", 
              name_.c_str(), temp_meta_file_path.c_str(), buffer.size(), n);
    rc = RC::IOERR_WRITE;
  } else {
    error_code ec;
    filesystem::rename(temp_meta_file_path, meta_file_path, ec);
    if (ec) {
      LOG_ERROR("Failed to rename db meta file. db=%s, file=%s, errno=%s", 
                name_.c_str(), temp_meta_file_path.c_str(), ec.message().c_str());
      rc = RC::IOERR_WRITE;
    } else {

      LOG_INFO("Successfully write db meta file. db=%s, file=%s, check_point_lsn=%ld", 
               name_.c_str(), temp_meta_file_path.c_str(), check_point_lsn_);
    }
  }

  return rc;
}

RC Db::init_dblwr_buffer()
{
  auto dblwr_buffer = static_cast<DiskDoubleWriteBuffer *>(buffer_pool_manager_->get_dblwr_buffer());
  RC   rc           = dblwr_buffer->recover();
  if (OB_FAIL(rc)) {
    LOG_ERROR("fail to recover in dblwr buffer");
    return rc;
  }

  return RC::SUCCESS;
}

RC Db::rename_table(const string &old_name, const string &new_name)
{
  // 如果相同，这是一个无操作 (no-op)，直接返回成功。
  if (old_name == new_name) {
    return RC::SUCCESS;
  }

  // 1. 检查旧表是否存在
  Table *table = find_table(old_name.c_str());
  if (nullptr == table) {
    LOG_WARN("Table to rename not found: %s", old_name.c_str());
    return RC::SCHEMA_TABLE_NOT_EXIST;
  }

  // 2. 检查新表名是否已存在
  if (nullptr != find_table(new_name.c_str())) {
    LOG_WARN("Target table name already exists: %s", new_name.c_str());
    return RC::SCHEMA_TABLE_EXIST;
  }

  // 3. 调用 Table 对象的 rename 方法执行实际的文件操作和元数据修改
  RC rc = table->rename(new_name);
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to perform rename operation on table object '%s'", old_name.c_str());
    // 此时可能处于中间状态，需要手动恢复
    return rc;
  }
  
  // 4. 更新 Db 内存中的 opened_tables_ 映射
  opened_tables_.erase(old_name);
  opened_tables_[new_name] = table;

  LOG_INFO("Table '%s' successfully renamed to '%s'.", old_name.c_str(), new_name.c_str());
  return RC::SUCCESS;
}

// 辅助函数：将旧记录转换为新记录格式
static RC transform_record(const Record &old_record, Record &new_record,
                           const TableMeta &old_meta, const TableMeta &new_meta,
                           const std::map<string, string> &name_map,
                           LobFileHandler *old_lob_handler,
                           LobFileHandler *new_lob_handler) // 感知到 LOB 变化的处理
{
  // 1. 初始化新记录
  RC rc = new_record.new_record(new_meta.record_size());
  if (rc != RC::SUCCESS) {
    return rc;
  }
  // 2. 清零新记录（包括其空值位图）
  memset(new_record.data(), 0, new_meta.record_size());

  // 3. 创建新旧空值位图的访问器
  int old_user_fields = old_meta.field_num() - old_meta.sys_field_num();
  int new_user_fields = new_meta.field_num() - new_meta.sys_field_num();
  
  common::Bitmap old_null_bitmap(const_cast<char*>(old_record.data()), old_user_fields);
  common::Bitmap new_null_bitmap(new_record.data(), new_user_fields);

  // 4. 遍历旧表元数据 (跳过系统字段)
  for (int i = old_meta.sys_field_num(); i < old_meta.field_num(); ++i) {
    const FieldMeta* old_field = old_meta.field(i);
    string old_name = old_field->name();
    string target_name_in_new_meta;

    // 5. 查找该字段在新表中的名称
    auto it = name_map.find(old_name);
    if (it != name_map.end()) {
      // 这是一个 CHANGE COLUMN，使用新名称
      target_name_in_new_meta = it->second;
    } else {
      // 这是一个普通字段
      target_name_in_new_meta = old_name;
    }

    // 6. 在新元数据中查找该字段
    const FieldMeta* new_field = new_meta.field(target_name_in_new_meta.c_str());

    // 7. 执行迁移
    if (new_field != nullptr) {
      // 字段存在 (ADD/CHANGE/普通)
      
      // 8. 检查 NULL 值
      bool is_null = false;
      if (old_field->nullable()) {
        is_null = old_null_bitmap.get_bit(old_field->field_id());
      }

      if (is_null) {
        // 8a. 如果是 NULL，则在新位图中设置 NULL
        new_null_bitmap.set_bit(new_field->field_id());
      } 
      else if (old_field->type() == AttrType::TEXTS) {
        // 8b. LOB 处理逻辑
        // 1. 从旧记录中获取旧的 LobRef
        // (逻辑参考 tuple.h::cell_at )
        const LobRef &old_lob_ref = *reinterpret_cast<const LobRef *>(old_record.data() + old_field->offset());

        if (lob_ref_valid(old_lob_ref)) {
          // 2. 从旧 LOB 文件中读取数据
          vector<char> buffer(old_lob_ref.length);
          rc = old_lob_handler->get_data(old_lob_ref.offset, old_lob_ref.length, buffer.data());
          if (rc != RC::SUCCESS) return rc;

          // 3. 将数据写入新 LOB 文件
          int64_t new_offset = 0;
          rc = new_lob_handler->insert_data(new_offset, old_lob_ref.length, buffer.data());
          if (rc != RC::SUCCESS) return rc;

          // 4. 将新的 LobRef 写入新记录
          LobRef *new_lob_ref = reinterpret_cast<LobRef *>(new_record.data() + new_field->offset());
          *new_lob_ref = make_lob_ref(new_offset, old_lob_ref.length);
        } else {
          // LOB 引用无效（例如空字符串），只需将 0 写入新 LOB 引用
          LobRef *new_lob_ref = reinterpret_cast<LobRef *>(new_record.data() + new_field->offset());
          *new_lob_ref = make_lob_ref(-1, 0);
        }
      } else {
        // 8c. 如果非 NULL，则拷贝数据 (原逻辑)
        // (不需要清除新位图的位，因为它在 memset 时已为 0)
        memcpy(new_record.data() + new_field->offset(),
              old_record.data() + old_field->offset(),
              old_field->len()); // 长度使用 old_field，因为类型不变
      }
    }
    // else:
    // 字段在 new_meta 中不存在，说明这是一个 DROP COLUMN 操作，
    // 什么也不做，数据被自然丢弃。
  }

  // 9. 处理 ADD COLUMN
  // 我们需要遍历新表，如果某个字段在旧表中不存在，
  // 且它允许为NULL (来自 yacc 的 $$ = 1)，应将其默认值设为NULL。
  for (int i = new_meta.sys_field_num(); i < new_meta.field_num(); ++i) {
    const FieldMeta* new_field = new_meta.field(i);
    string new_name = new_field->name();
    
    // 查找这个新字段是否来自旧表 (处理 CHANGE COLUMN)
    string old_name_to_find = new_name;
    for (const auto& pair : name_map) {
      if (pair.second == new_name) {
        old_name_to_find = pair.first;
        break;
      }
    }
    
    const FieldMeta* old_field = old_meta.field(old_name_to_find.c_str());
    
    if (old_field == nullptr) {
      // 这是一个新字段 (ADD COLUMN)
      // 它的数据已在 memset 时被清零。
      // 我们检查它是否允许为 NULL（现在默认为 true）。
      if (new_field->nullable()) {
        // 设置空值位图的对应位为 1
        LOG_INFO("transform_record: ADD COLUMN '%s'. Setting bit for field_id=%d", 
                 new_field->name(), new_field->field_id());
        new_null_bitmap.set_bit(new_field->field_id());
      }
    }
  }
  return RC::SUCCESS;
}

std::map<string, string> column_name_map;

RC Db::alter_table(const AlterTableStmt &stmt)
{
    RC rc = RC::SUCCESS;  
    const string &table_name = stmt.get_table_name();

    // 1. 查找原始表
    Table *old_table = find_table(table_name.c_str());
    if (nullptr == old_table) {
        LOG_WARN("Table to alter not found", "table", table_name.c_str());
        return RC::SCHEMA_TABLE_NOT_EXIST;
    }

    // 2. 创建一份新的元数据副本，并在其上执行修改
    TableMeta new_meta = old_table->table_meta();
    switch (stmt.get_alter_type()) {
        case AlterTableStmt::ADD_COLUMN:
            rc = new_meta.add_column(*stmt.get_attr_info());
            break;
        case AlterTableStmt::DROP_COLUMN:
            rc = new_meta.drop_column(stmt.get_column_name());
            break;
        case AlterTableStmt::CHANGE_COLUMN:
            rc = new_meta.change_column(stmt.get_column_name(), stmt.get_new_column_name(), *stmt.get_attr_info());
            column_name_map[stmt.get_column_name()] = stmt.get_new_column_name();
            break;
        case AlterTableStmt::ADD_INDEX: {
            // --- 处理 ADD INDEX / ADD FULLTEXT INDEX ---
            const auto& col_names = stmt.get_index_columns();
            std::vector<const FieldMeta *> field_metas;
            field_metas.reserve(col_names.size());

            for (const string& col_name : col_names) {
                const FieldMeta* field = old_table->table_meta().field(col_name.c_str());
                if (field == nullptr) {
                    LOG_WARN("Column not found for index", "table", table_name.c_str(), "column", col_name.c_str());
                    return RC::SCHEMA_FIELD_MISSING;
                }
                field_metas.push_back(field);
            }

            // 调用 table->create_index，它会转发到 heap_table_engine 
            rc = old_table->create_index(
                            nullptr, // TODO: 事务支持
                            field_metas,
                            stmt.get_index_name().c_str(),
                            stmt.is_unique(),
                            stmt.get_index_type(),
                            stmt.get_parser_name().c_str()
            );
            
            // create_index 内部已经处理了元数据持久化
            // 所以这里我们不需要执行下面的影子表逻辑。
            return rc; // 直接返回
        }
        default:
            return RC::INVALID_ARGUMENT;
    }
    if (rc != RC::SUCCESS) return rc;

    // 3. 创建影子表
    string temp_table_name = table_name + "__alter_temp";
    // 确保临时表不存在
    if (find_table(temp_table_name.c_str()) != nullptr) {
        drop_table(temp_table_name.c_str());
    }

    // 使用新的元数据创建影子表
    // 这里需要手动构造 AttrInfoSqlNode 列表
    vector<AttrInfoSqlNode> new_attrs;
    for(int i = new_meta.sys_field_num(); i < new_meta.field_num(); ++i) {
        const FieldMeta* fm = new_meta.field(i);
        new_attrs.push_back({fm->type(), fm->name(), (size_t)fm->len()});
    }

    // 注意：create_table 会创建物理文件并将其加入 opened_tables_
    rc = create_table(temp_table_name.c_str(), new_attrs, new_meta.primary_keys(), new_meta.storage_format());
    if (rc != RC::SUCCESS) {
        LOG_ERROR("Failed to create shadow table for ALTER.", "table", temp_table_name.c_str());
        return rc;
    }
    Table *shadow_table = find_table(temp_table_name.c_str());

    // 4. 迁移数据
    RecordScanner *scanner = nullptr;
    rc = old_table->get_record_scanner(scanner, nullptr, ReadWriteMode::READ_ONLY);
    if (rc != RC::SUCCESS) {
        LOG_ERROR("Failed to get record scanner for old table.", "table", table_name.c_str());
        drop_table(temp_table_name.c_str());
        return rc;
    }

    Record old_record, new_record;
    while ((rc = scanner->next(old_record)) == RC::SUCCESS) {
        // rc = transform_record(old_record, new_record, old_table->table_meta(), new_meta);
        rc = transform_record(old_record, 
                              new_record, 
                              old_table->table_meta(), 
                              shadow_table->table_meta(), column_name_map,
                              old_table->lob_handler(),
                              shadow_table->lob_handler());
        if (rc != RC::SUCCESS) break;
        
        // 调用影子表的 insert_record
        rc = shadow_table->insert_record(new_record);
        if (rc != RC::SUCCESS) break;
    }
    scanner->close_scan();
    delete scanner;

    if (rc != RC::SUCCESS && rc != RC::RECORD_EOF) {
        LOG_ERROR("Failed during data migration for ALTER.", "rc", strrc(rc));
        drop_table(temp_table_name.c_str());
        return rc;
    }

    rc = RC::SUCCESS;

    // 5. 为影子表重建索引
    // 必须从 shadow_table 持久化的元数据中获取指针，
    // 而不是从 Db::alter_table 的局部栈变量 new_meta 中获取。
    const TableMeta& persistent_meta = shadow_table->table_meta();

    for (int i = 0; i < persistent_meta.index_num(); ++i) {
        const IndexMeta* index_meta = persistent_meta.index(i);

        // 兼容 create_index 的签名
        std::vector<const FieldMeta *> field_metas_for_index;
        
        // (逻辑来自 bplus_tree_index.cpp:open())
        const auto &indexed_fields = index_meta->fields();
        if (indexed_fields.empty()) {
            // 兼容旧的单字段索引
             const FieldMeta* field_meta = persistent_meta.field(index_meta->field());
             if (field_meta == nullptr) {
                 LOG_ERROR("Invalid index meta, field not found.", "index", index_meta->name());
                 rc = RC::INTERNAL;
                 break;
             }
             field_metas_for_index.push_back(field_meta);
        } else {
            field_metas_for_index.reserve(indexed_fields.size());
            for (const std::string &field_name : indexed_fields) {
                const FieldMeta *field_meta = persistent_meta.field(field_name.c_str());
                if (field_meta == nullptr) {
                    LOG_ERROR("Invalid index meta, field not found.", "index", index_meta->name(), "field", field_name.c_str());
                    rc = RC::INTERNAL;
                    break;
                }
                field_metas_for_index.push_back(field_meta);
            }
        }
        if (rc != RC::SUCCESS) break;

        rc = shadow_table->create_index(nullptr, 
                                        field_metas_for_index, 
                                        index_meta->name(), 
                                        index_meta->is_unique(), 
                                        stmt.get_index_type(),
                                        stmt.get_parser_name().c_str()); 
        
        if (rc != RC::SUCCESS) {
            LOG_ERROR("Failed to rebuild index on shadow table.", "index", index_meta->name());
            break; 
        }
    }
    
    // 检查重建索引循环是否出错
    if (rc != RC::SUCCESS) {
        drop_table(temp_table_name.c_str());
        return rc;
    }

    // 6. 切换阶段：采用“先销毁，后上位”的策略

    // 6a. 从 opened_tables_ 中移除旧表条目，以便后续的 delete old_table
    opened_tables_.erase(table_name);
    
    // 6b. 删除旧表的物理文件 (.data, .table, .index 等)
    rc = old_table->drop_physical_files();
    if (rc != RC::SUCCESS) {
         LOG_PANIC("Failed to drop old physical files, table is in inconsistent state!", "table", table_name.c_str());
         // 即使失败，也要尝试清理内存
         delete old_table;
         return rc;
    }
    
    // 6c. 删除旧表的内存对象 (Table, TableEngine, DiskBufferPool)，并从 BPM 中注销
    delete old_table;
    old_table = nullptr;

    // 6d. 将影子表的物理文件重命名为原表名
    rc = shadow_table->rename(table_name);
    if (rc != RC::SUCCESS) {
        LOG_PANIC("Failed to rename shadow table, table is in inconsistent state!", "table", table_name.c_str());
        // 此时旧表已不存在，但新表也未就位，处于严重不一致状态
        return rc;
    }

    // 6e. 同步更新缓冲池管理器的状态
    string temp_data_file = table_data_file(path_.c_str(), temp_table_name.c_str());
    string new_data_file = table_data_file(path_.c_str(), table_name.c_str());
    buffer_pool_manager_->rename_file(temp_data_file.c_str(), new_data_file.c_str());
    // 遍历新表（即原来的影子表）的所有索引
    const TableMeta& shadow_table_meta = shadow_table->table_meta();
    for (int i = 0; i < shadow_table_meta.index_num(); ++i) {
        const IndexMeta* index_meta = shadow_table_meta.index(i);
        
        // 构建临时索引文件名和新的索引文件名
        string temp_index_file = table_index_file(path_.c_str(), temp_table_name.c_str(), index_meta->name());
        string new_index_file = table_index_file(path_.c_str(), table_name.c_str(), index_meta->name());
        
        // 通知 BufferPoolManager 更新其内部状态
        buffer_pool_manager_->rename_file(temp_index_file.c_str(), new_index_file.c_str());
    }

    // 7. 更新内存状态
    // a. 从 opened_tables_ 中移除影子表的临时条目
    opened_tables_.erase(temp_table_name);
    // b. 将原表名指向新的 Table 对象 (即原来的 shadow_table)
    opened_tables_[table_name] = shadow_table;

    LOG_INFO("Table successfully altered.", "table", table_name.c_str());
    return RC::SUCCESS;
}

LogHandler        &Db::log_handler() { return *log_handler_; }
BufferPoolManager &Db::buffer_pool_manager() { return *buffer_pool_manager_; }
TrxKit            &Db::trx_kit() { return *trx_kit_; }
