/* Copyright (c) 2021 Xie Meiyi(xiemeiyi@hust.edu.cn) and OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "storage/table/heap_table_engine.h"
#include "storage/record/heap_record_scanner.h"
#include "common/log/log.h"
#include "storage/index/bplus_tree_index.h"
#include "storage/common/meta_util.h"
#include "storage/index/full_text_index.h" // 包含 FullTextIndex
#include "storage/db/db.h"
// 在 heap_table_engine.cpp 文件顶部添加 C++17 filesystem 头文件
#include <filesystem>


HeapTableEngine::~HeapTableEngine()
{
  if (record_handler_ != nullptr) {
    delete record_handler_;
    record_handler_ = nullptr;
  }

  if (data_buffer_pool_ != nullptr) {
    data_buffer_pool_->close_file();
    data_buffer_pool_ = nullptr;
  }

  for (vector<Index *>::iterator it = indexes_.begin(); it != indexes_.end(); ++it) {
    Index *index = *it;
    delete index;
  }
  indexes_.clear();

  LOG_INFO("Table has been closed: %s", table_meta_->name());
}
RC HeapTableEngine::insert_record(Record &record)
{
  RC rc = RC::SUCCESS;
  rc    = record_handler_->insert_record(record.data(), table_meta_->record_size(), &record.rid());
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Insert record failed. table name=%s, rc=%s", table_meta_->name(), strrc(rc));
    return rc;
  }
  
  std::vector<int> doc_lengths;
  rc = insert_entry_of_indexes(record.data(), record.rid(), doc_lengths);
  if (rc != RC::SUCCESS) {  // 可能出现了键值重复
    std::vector<int> rollback_doc_lengths; 
    RC rc2 = delete_entry_of_indexes(record.data(), record.rid(), false /*error_on_not_exists*/, rollback_doc_lengths);
    if (rc2 != RC::SUCCESS) {
      LOG_ERROR("Failed to rollback index data when insert index entries failed. table name=%s, rc=%d:%s",
                table_meta_->name(), rc2, strrc(rc2));
    }
    rc2 = record_handler_->delete_record(&record.rid());
    if (rc2 != RC::SUCCESS) {
      LOG_PANIC("Failed to rollback record data when insert index entries failed. table name=%s, rc=%d:%s",
                table_meta_->name(), rc2, strrc(rc2));
    }
  }

  // 成功插入，更新元数据统计
  if (rc == RC::SUCCESS) {
    for (size_t i = 0; i < indexes_.size(); ++i) {
      if (doc_lengths[i] > 0) {
        const char* index_name = indexes_[i]->index_meta().name();
        int doc_delta = 1;
        int64_t token_delta = doc_lengths[i];
        // 更新副本 A (TableMeta)
        table_meta_->update_index_stats(index_name, doc_delta, token_delta);
        // 更新副本 B (Index* 对象)
        indexes_[i]->index_meta().update_doc_stats(doc_delta, token_delta);
      }
    }
  }
  return rc;
}

RC HeapTableEngine::insert_chunk(const Chunk& chunk)
{
  RC rc = RC::SUCCESS;
  rc    = record_handler_->insert_chunk(chunk, table_meta_->record_size());
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Insert chunk failed. table name=%s, rc=%s", table_meta_->name(), strrc(rc));
    return rc;
  }

  // TODO: insert chunk support update index
  return rc;
}

RC HeapTableEngine::visit_record(const RID &rid, function<bool(Record &)> visitor)
{
  return record_handler_->visit_record(rid, visitor);
}

RC HeapTableEngine::get_record(const RID &rid, Record &record)
{
  RC rc = record_handler_->get_record(rid, record);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to visit record. rid=%s, table=%s, rc=%s", rid.to_string().c_str(), table_meta_->name(), strrc(rc));
    return rc;
  }

  return rc;
}

RC HeapTableEngine::delete_record(const Record &record)
{
  RC rc = RC::SUCCESS;
  std::vector<int> doc_lengths;
  rc = delete_entry_of_indexes(record.data(), record.rid(), true, doc_lengths);
  if (rc != RC::SUCCESS) {
    return rc; // 删除索引失败，不继续删除数据
  }

  // 成功删除索引，更新元数据
  for (size_t i = 0; i < indexes_.size(); ++i) {
    if (doc_lengths[i] > 0) {
      const char* index_name = indexes_[i]->index_meta().name();
      int doc_delta = -1;
      int64_t token_delta = -doc_lengths[i];
      // 更新副本 A (TableMeta)
      table_meta_->update_index_stats(index_name, doc_delta, token_delta);
      // 更新副本 B (Index* 对象)
      indexes_[i]->index_meta().update_doc_stats(doc_delta, token_delta);
    }
  }
  rc = record_handler_->delete_record(&record.rid());
  return rc;
}

RC HeapTableEngine::get_record_scanner(RecordScanner *&scanner, Trx *trx, ReadWriteMode mode)
{
  // 注意，传入的 condition_filter 为 nullptr，当前的条件过滤在物理算子层通过表达式计算完成，并非在存储层完成
  scanner = new HeapRecordScanner(table_, *data_buffer_pool_, trx, db_->log_handler(), mode, nullptr);
  RC rc = scanner->open_scan();
  if (rc != RC::SUCCESS) {
    LOG_ERROR("failed to open scanner. rc=%s", strrc(rc));
  }
  return rc;
}

RC HeapTableEngine::get_chunk_scanner(ChunkFileScanner &scanner, Trx *trx, ReadWriteMode mode)
{
  RC rc = scanner.open_scan_chunk(table_, *data_buffer_pool_, db_->log_handler(), mode);
  if (rc != RC::SUCCESS) {
    LOG_ERROR("failed to open scanner. rc=%s", strrc(rc));
  }
  return rc;
}

RC HeapTableEngine::create_index(Trx *trx, const std::vector<const FieldMeta *> &field_metas, 
                                 const char *index_name, bool is_unique,
                                 IndexMeta::IndexType index_type, const char *parser_name)
{
  if (common::is_blank(index_name) || field_metas.empty()) {
    LOG_INFO("Invalid input arguments, table name is %s, index_name is blank or field list is empty", table_meta_->name());
    return RC::INVALID_ARGUMENT;
  }

  for (const FieldMeta *field_meta : field_metas) {
    if (field_meta == nullptr) {
      LOG_INFO("Invalid field meta when creating index. table=%s, index=%s", table_meta_->name(), index_name);
      return RC::INVALID_ARGUMENT;
    }
    // B+ 树索引不支持 TEXT
    if (index_type == IndexMeta::IndexType::BTREE && field_meta->type() == AttrType::TEXTS) {
      LOG_INFO("Cannot create index on TEXT column. table=%s, field=%s", table_meta_->name(), field_meta->name());
      return RC::UNSUPPORTED;
    }
  }

  IndexMeta new_index_meta;

  RC rc = new_index_meta.init(index_name, field_metas, is_unique, index_type, parser_name);
  if (rc != RC::SUCCESS) {
    LOG_INFO("Failed to init IndexMeta in table:%s, index_name:%s", table_meta_->name(), index_name);
    return rc;
  }

  // 创建索引相关数据
  auto join_field_names = [&field_metas]() {
    std::string names;
    for (size_t i = 0; i < field_metas.size(); ++i) {
      if (i != 0) {
        names += ",";
      }
      names += field_metas[i]->name();
    }
    return names;
  };

  // --- 根据 index_type 实例化不同的索引类型 ---
  Index          *index      = nullptr;
  string          index_file = table_index_file(db_->path().c_str(), table_meta_->name(), index_name);

  if (index_type == IndexMeta::IndexType::FULLTEXT) {
    // 1. 创建全文索引
    if (field_metas.size() != 1) {
      LOG_WARN("FullText index only supports single column.", "table", table_meta_->name(), "index", index_name);
      return RC::INVALID_ARGUMENT;
    }
    index = new FullTextIndex();
    rc = index->create(table_, index_file.c_str(), new_index_meta, field_metas);
    if (rc != RC::SUCCESS) {
      delete index;
      LOG_ERROR("Failed to create full text index. table=%s, index=%s, file=%s, rc=%d:%s",
          table_meta_->name(), index_name, index_file.c_str(), rc, strrc(rc));
      return rc;
    }
  } else {
    // 2. 创建 B+ 树索引 (原有逻辑)
    index = new BplusTreeIndex();
    rc = index->create(table_, index_file.c_str(), new_index_meta, field_metas);
    if (rc != RC::SUCCESS) {
      delete index;
      LOG_ERROR("Failed to create bplus tree index. table=%s, index=%s, fields=%s, file=%s, rc=%d:%s",
          table_meta_->name(), index_name, join_field_names().c_str(), index_file.c_str(), rc, strrc(rc));
      return rc;
    }
  }

  // 遍历当前的所有数据，插入这个索引
  RecordScanner *scanner = nullptr;
  rc = get_record_scanner(scanner, trx, ReadWriteMode::READ_ONLY);
  if (rc != RC::SUCCESS) {
      LOG_WARN("failed to create scanner while creating index. table=%s, index=%s, rc=%s",
        table_meta_->name(), index_name, strrc(rc));
    return rc;
  }

  // --- BM25 统计 ---
  uint64_t total_doc_count = 0;
  uint64_t total_token_count = 0;

  Record record;
  while (OB_SUCC(rc = scanner->next(record))) {
    int docLength = 0;
    rc = index->insert_entry(record.data(), &record.rid(), docLength);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to insert record into index while creating index. table=%s, index=%s, rc=%s",
               table_meta_->name(), index_name, strrc(rc));
      return rc;
    }
    total_doc_count++;
    total_token_count += docLength;
  }
  if (RC::RECORD_EOF == rc) {
    rc = RC::SUCCESS;
  } else {
    LOG_WARN("failed to insert record into index while creating index. table=%s, index=%s, rc=%s",
             table_meta_->name(), index_name, strrc(rc));
    return rc;
  }
  scanner->close_scan();
  delete scanner;
  LOG_INFO("inserted all records into new index. table=%s, index=%s", table_meta_->name(), index_name);

  indexes_.push_back(index);

  /// 接下来将这个索引放到表的元数据中
  // --- 在元数据持久化之前，设置统计信息 ---
  new_index_meta.set_doc_stats(total_doc_count, total_token_count);

  // 同步更新 Index* (副本 B) 中的 IndexMeta
  index->index_meta().set_doc_stats(total_doc_count, total_token_count);

  TableMeta new_table_meta(*table_meta_);
  rc = new_table_meta.add_index(new_index_meta);
  if (rc != RC::SUCCESS) {
  LOG_ERROR("Failed to add index (%s) on table (%s). error=%d:%s", index_name, table_meta_->name(), rc, strrc(rc));
    return rc;
  }

  /// 内存中有一份元数据，磁盘文件也有一份元数据。修改磁盘文件时，先创建一个临时文件，写入完成后再rename为正式文件
  /// 这样可以防止文件内容不完整
  // 创建元数据临时文件
  string  tmp_file = table_meta_file(db_->path().c_str(), table_meta_->name()) + ".tmp";
  fstream fs;
  fs.open(tmp_file, ios_base::out | ios_base::binary | ios_base::trunc);
  if (!fs.is_open()) {
    LOG_ERROR("Failed to open file for write. file name=%s, errmsg=%s", tmp_file.c_str(), strerror(errno));
    return RC::IOERR_OPEN;  // 创建索引中途出错，要做还原操作
  }
  if (new_table_meta.serialize(fs) < 0) {
    LOG_ERROR("Failed to dump new table meta to file: %s. sys err=%d:%s", tmp_file.c_str(), errno, strerror(errno));
    return RC::IOERR_WRITE;
  }
  fs.close();

  // 覆盖原始元数据文件
  string meta_file = table_meta_file(db_->path().c_str(), table_meta_->name());

  int ret = rename(tmp_file.c_str(), meta_file.c_str());
  if (ret != 0) {
    LOG_ERROR("Failed to rename tmp meta file (%s) to normal meta file (%s) while creating index (%s) on table (%s). "
              "system error=%d:%s",
              tmp_file.c_str(), meta_file.c_str(), index_name, table_meta_->name(), errno, strerror(errno));
    return RC::IOERR_WRITE;
  }


  rc = table_meta_->add_index(new_index_meta);
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to add index (%s) into table meta after persisting. table=%s, rc=%s",
        index_name, table_meta_->name(), strrc(rc));
    return rc;
  }

  LOG_INFO("Successfully added a new index (%s) on the table (%s)", index_name, table_meta_->name());
  return rc;
}

RC HeapTableEngine::drop_index(Trx *trx, const char *index_name)
{
  // 安全删除索引的实现：先在 meta 副本上移除并持久化，再 swap 到内存，最后释放内存对象并删除磁盘文件。

  if (common::is_blank(index_name)) {
    LOG_ERROR("Index name cannot be empty");
    return RC::INVALID_ARGUMENT;
  }

  // 1) 确保索引在元数据中存在
  const IndexMeta *im = table_meta_->index(index_name);
  if (im == nullptr) {
    LOG_WARN("Index (%s) on table (%s) does not exist.", index_name, table_meta_->name());
    return RC::NOTFOUND;
  }

  // 2) 在 TableMeta 副本上删除索引并持久化到临时文件
  TableMeta new_table_meta(*table_meta_);
  RC rc = new_table_meta.delete_index(index_name);
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to remove index meta in copy. table=%s, index=%s, rc=%d:%s",
              table_meta_->name(), index_name, rc, strrc(rc));
    return rc;
  }

  string tmp_file = table_meta_file(db_->path().c_str(), table_meta_->name()) + ".tmp";
  fstream fs;
  fs.open(tmp_file, ios_base::out | ios_base::binary | ios_base::trunc);
  if (!fs.is_open()) {
    LOG_ERROR("Failed to open tmp meta file for write: %s, errmsg=%s", tmp_file.c_str(), strerror(errno));
    return RC::IOERR_OPEN;
  }
  if (new_table_meta.serialize(fs) < 0) {
    LOG_ERROR("Failed to dump new table meta to file: %s. sys err=%d:%s", tmp_file.c_str(), errno, strerror(errno));
    fs.close();
    // cleanup tmp
    std::error_code ec_rm;
    std::filesystem::remove(std::filesystem::path(tmp_file), ec_rm);
    return RC::IOERR_WRITE;
  }
  fs.close();

  string meta_file = table_meta_file(db_->path().c_str(), table_meta_->name());
  if (rename(tmp_file.c_str(), meta_file.c_str()) != 0) {
    LOG_ERROR("Failed to rename tmp meta file (%s) to meta file (%s) while dropping index (%s) on table (%s). system error=%d:%s",
              tmp_file.c_str(), meta_file.c_str(), index_name, table_meta_->name(), errno, strerror(errno));
    // attempt to remove tmp
    std::error_code ec_rm;
    std::filesystem::remove(std::filesystem::path(tmp_file), ec_rm);
    return RC::IOERR_WRITE;
  }

  // 3) swap 新 meta 到内存
  table_meta_->swap(new_table_meta);

  // 4) 释放内存中的 Index*（如果存在），并从 indexes_ 中移除
  Index *to_delete = nullptr;
  for (auto it = indexes_.begin(); it != indexes_.end(); ++it) {
    Index *idx = *it;
    if (0 == strcmp(idx->index_meta().name(), index_name)) {
      to_delete = idx;
      indexes_.erase(it);
      break;
    }
  }
  if (to_delete != nullptr) {
    delete to_delete;
  } else {
    LOG_WARN("Index %s not opened in memory for table %s (may only exist in meta)", index_name, table_meta_->name());
  }

  // 5) 删除磁盘文件（若不存在则警告）
  string index_file = table_index_file(db_->path().c_str(), table_meta_->name(), index_name);
  if (std::filesystem::exists(index_file)) {
    std::error_code ec;
    std::filesystem::remove(std::filesystem::path(index_file), ec);
    if (ec) {
      LOG_ERROR("Failed to remove index file %s, error: %s", index_file.c_str(), ec.message().c_str());
      return RC::FILE_REMOVE;
    }
    LOG_INFO("Index file removed: %s", index_file.c_str());
  } else {
    LOG_WARN("Index file %s does not exist on disk when dropping index %s on table %s", index_file.c_str(), index_name, table_meta_->name());
  }

  LOG_INFO("Successfully dropped index (%s) on the table (%s)", index_name, table_meta_->name());
  return RC::SUCCESS;
}

RC HeapTableEngine::insert_entry_of_indexes(const char *record, const RID &rid, std::vector<int>& doc_lengths)
{
  doc_lengths.clear();
  doc_lengths.reserve(indexes_.size());

  RC rc = RC::SUCCESS;
  for (Index *index : indexes_) {
    int docLength = 0;
    rc = index->insert_entry(record, &rid, docLength);
    doc_lengths.push_back(docLength);
    if (rc != RC::SUCCESS) {
      break;
    }
  }
  return rc;
}

RC HeapTableEngine::delete_entry_of_indexes(const char *record, const RID &rid, bool error_on_not_exists, std::vector<int>& doc_lengths)
{
  doc_lengths.clear();
  doc_lengths.reserve(indexes_.size());

  RC rc = RC::SUCCESS;
  for (Index *index : indexes_) {
    int docLength = 0;
    rc = index->delete_entry(record, &rid, docLength);
    doc_lengths.push_back(docLength);
    if (rc != RC::SUCCESS) {
      // 如果是因为索引条目不存在而失败
      if ((rc == RC::RECORD_NOT_EXIST || rc == RC::RECORD_INVALID_KEY) && !error_on_not_exists) {
        // 忽略这个错误，继续处理其他索引
        rc = RC::SUCCESS;
        continue;
      }
      // 其他错误，直接返回
      break;
    }
  }
  return rc;
}

RC HeapTableEngine::sync()
{
  RC rc = RC::SUCCESS;
  for (Index *index : indexes_) {
    rc = index->sync();
    if (rc != RC::SUCCESS) {
      LOG_ERROR("Failed to flush index's pages. table=%s, index=%s, rc=%d:%s",
          table_meta_->name(),
          index->index_meta().name(),
          rc,
          strrc(rc));
      return rc;
    }
  }

  rc = data_buffer_pool_->flush_all_pages();
  LOG_INFO("Sync table over. table=%s", table_meta_->name());
  return rc;
}

Index *HeapTableEngine::find_index(const char *index_name) const
{
  for (Index *index : indexes_) {
    if (0 == strcmp(index->index_meta().name(), index_name)) {
      return index;
    }
  }
  return nullptr;
}
Index *HeapTableEngine::find_index_by_field(const char *field_name) const
{
  const IndexMeta *index_meta = table_meta_->find_index_by_field(field_name);
  if (index_meta != nullptr) {
    return this->find_index(index_meta->name());
  }
  return nullptr;
}

RC HeapTableEngine::init()
{
  string data_file = table_data_file(db_->path().c_str(), table_meta_->name());

  BufferPoolManager &bpm = db_->buffer_pool_manager();
  RC                 rc  = bpm.open_file(db_->log_handler(), data_file.c_str(), data_buffer_pool_);
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to open disk buffer pool for file:%s. rc=%d:%s", data_file.c_str(), rc, strrc(rc));
    return rc;
  }

  record_handler_ = new RecordFileHandler(table_meta_->storage_format());

  rc = record_handler_->init(*data_buffer_pool_, db_->log_handler(), table_meta_, table_->lob_handler_);
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to init record handler. rc=%s", strrc(rc));
    delete record_handler_;
    record_handler_ = nullptr;
    return rc;
  }

  return rc;
}

RC HeapTableEngine::open()
{
  RC rc = RC::SUCCESS;
  // init 打开数据文件（将数据文件与 DiskBufferPool 关联并加载文件头页）并创建和初始化 record handler
  init();
  // 打开所有索引文件并将索引对象加入到 indexes_ 中
  const int index_num = table_meta_->index_num();
  for (int i = 0; i < index_num; i++) {
    const IndexMeta *index_meta = table_meta_->index(i);
    std::vector<const FieldMeta *> field_metas;
    const auto                    &indexed_fields = index_meta->fields();
    if (!indexed_fields.empty()) {
      field_metas.reserve(indexed_fields.size());
      for (const std::string &field_name : indexed_fields) {
        const FieldMeta *field_meta = table_meta_->field(field_name.c_str());
        if (field_meta == nullptr) {
          LOG_ERROR("Found invalid index meta info which has a non-exists field. table=%s, index=%s, field=%s",
              table_meta_->name(), index_meta->name(), field_name.c_str());
          return RC::INTERNAL;
        }
        field_metas.push_back(field_meta);
      }
    } else {
      const FieldMeta *field_meta = table_meta_->field(index_meta->field());
      if (field_meta == nullptr) {
        LOG_ERROR("Found invalid index meta info which has a non-exists field. table=%s, index=%s, field=%s",
            table_meta_->name(), index_meta->name(), index_meta->field());
        return RC::INTERNAL;
      }
      field_metas.push_back(field_meta);
    }

    if (field_metas.empty()) {
      LOG_ERROR("Index meta contains no fields. table=%s, index=%s", table_meta_->name(), index_meta->name());
      // skip cleanup
      //  do all cleanup action in destructive Table function
      return RC::INTERNAL;
    }

    Index*          index      = nullptr;
    string          index_file = table_index_file(db_->path().c_str(), table_meta_->name(), index_meta->name());
    
    if (index_meta->index_type() == IndexMeta::IndexType::FULLTEXT) {
        index = new FullTextIndex();
    } else {
        index = new BplusTreeIndex(); 
    }

    rc = index->open(table_, index_file.c_str(), *index_meta, field_metas);
    if (rc != RC::SUCCESS) {
      delete index;
      LOG_ERROR("Failed to open index. table=%s, index=%s, file=%s, rc=%s",
                table_meta_->name(), index_meta->name(), index_file.c_str(), strrc(rc));
      // skip cleanup
      //  do all cleanup action in destructive Table function.
      return rc;
    }
    indexes_.push_back(index);
  }
  return rc;
}

RC HeapTableEngine::drop_physical_files()
{
    RC rc = RC::SUCCESS;
    LOG_INFO("Dropping physical files for heap table '%s'.", table_meta_->name());

    // 步骤 1: 关闭所有索引文件的句柄
    // 这将通过 BplusTreeIndex::~BplusTreeIndex() -> BplusTreeIndex::close() 
    // -> BplusTreeHandler::close() -> DiskBufferPool::close_file() 
    // 来释放文件句柄并从 BufferPoolManager 中注销。
    for (Index *index : indexes_) {
        delete index;
    }
    indexes_.clear(); // 清空向量，因为指针已失效

    // 步骤 2: 关闭数据文件的句柄
    if (data_buffer_pool_) {
        data_buffer_pool_->close_file();
        data_buffer_pool_ = nullptr; // 防止在析构函数中二次关闭
    }

    // --- 现在所有文件句柄都已关闭，可以安全地删除文件 ---

    // 步骤 3: 删除所有索引的物理文件
    // 我们需要从元数据中获取索引信息，因为内存中的 Index 对象已被销毁
    for (int i = 0; i < table_meta_->index_num(); ++i) {
        const IndexMeta* index_meta = table_meta_->index(i);
        string index_file_path = table_index_file(db_->path().c_str(), table_meta_->name(), index_meta->name());
        if (std::filesystem::exists(index_file_path)) {
            error_code ec;
            std::filesystem::remove(std::filesystem::path(index_file_path), ec);
            if (ec) {
                LOG_ERROR("Failed to remove index file %s, error: %s", index_file_path.c_str(), ec.message().c_str());
                rc = RC::FILE_REMOVE;
            } else {
                LOG_INFO("Index file removed: %s", index_file_path.c_str());
            }
        }
    }

    // 步骤 4: 删除数据文件
    string data_file_path = table_data_file(db_->path().c_str(), table_meta_->name());
    if (std::filesystem::exists(data_file_path)) {
        error_code ec;
        std::filesystem::remove(std::filesystem::path(data_file_path), ec);
        if (ec) {
            LOG_ERROR("Failed to remove data file %s, error: %s", data_file_path.c_str(), ec.message().c_str());
            rc = RC::FILE_REMOVE;
        } else {
            LOG_INFO("Data file removed: %s", data_file_path.c_str());
        }
    }

    return rc;
}

RC HeapTableEngine::update_record(const Record &old_record, Record &new_record, Trx *trx)
{
    const TableMeta &meta = *table_meta_;
    bool indexed_col_updated = false;

    // 1. 检查索引列
    for (int i = 0; i < meta.index_num(); ++i) {
        const IndexMeta *index_meta = meta.index(i);
        const FieldMeta *field = meta.field(index_meta->field());

        if (field != nullptr) {
            if (std::memcmp(old_record.data() + field->offset(), 
                            new_record.data() + field->offset(), 
                            field->len()) != 0)
            {
                indexed_col_updated = true;
                break;
            }
        }
    }

    // 2. 根据检查结果选择执行路径
    if (indexed_col_updated) {
        // --- 慢速路径：调用索引感知的更新函数 ---
        LOG_TRACE("HeapTableEngine: Performing index-aware in-place update.");
        return this->update_record_with_trx(old_record, new_record, trx);
    } else {
        // --- 快速路径：原地更新 (用于非索引字段) ---
        LOG_TRACE("HeapTableEngine: Performing in-place update for non-indexed column.");
        Record record_for_inplace_update = new_record;
        record_for_inplace_update.set_rid(old_record.rid()); 
        return this->update_record_inplace(record_for_inplace_update);
    }
}

RC HeapTableEngine::update_record_inplace(const Record &record)
{
    if (!record.rid().is_valid()) {
        return RC::INVALID_ARGUMENT;
    }
    return record_handler_->update_record(record.rid(), record.data());
}

RC HeapTableEngine::update_record_with_trx(const Record &old_record, const Record &new_record, Trx *trx)
{  
  RC rc = RC::SUCCESS;

  // ===================== 阶段一：前置检查 (Pre-check) =====================
  for (Index *index : indexes_) {
    rc = index->check_unique_conflict(new_record, old_record);
    if (rc != RC::SUCCESS) {
      return rc;
    }
  }

  // ===================== 阶段二：执行 (Execution) =====================
  
  // 步骤 1: 删除旧记录对应的所有索引条目。
  std::vector<int> old_doc_lengths;
  rc = delete_entry_of_indexes(old_record.data(), old_record.rid(), false, old_doc_lengths);
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to delete old index entries during update.", "table", table_meta_->name(), "rc", strrc(rc));
    // 注意：回滚删除的索引条目很困难，这里选择报错返回
    // 理论上应该回滚...
    return rc;
  }

  // 步骤 2: 原地更新数据行本身。
  Record record_for_update = new_record;
  record_for_update.set_rid(old_record.rid());

  // 这里的调用将转到 update_record_inplace -> record_handler_->update_record
  rc = update_record_inplace(record_for_update);
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to perform in-place update after deleting index entries.", "table", table_meta_->name(), "rc", strrc(rc));
    // 严重错误：数据已更新但索引未更新。尝试回滚索引...
    // (回滚 insert ... 理论上不可能失败)
    std::vector<int> tmp_lengths;
    insert_entry_of_indexes(old_record.data(), old_record.rid(), tmp_lengths);
    return rc;
  }

  // 步骤 3: 为新记录插入所有索引条目。
  std::vector<int> new_doc_lengths;
  rc = insert_entry_of_indexes(new_record.data(), old_record.rid(), new_doc_lengths);
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to insert new index entries after in-place update. This should not happen after pre-check.", "table", table_meta_->name(), "rc", strrc(rc));
    // 严重错误：尝试回滚
    // (省略... 理想情况下需要一个完整的2PC或回滚机制)
    return rc;
  }

  // 步骤 4: 更新元数据统计
  for (size_t i = 0; i < indexes_.size(); ++i) {
      int64_t token_delta = static_cast<int64_t>(new_doc_lengths[i]) - static_cast<int64_t>(old_doc_lengths[i]);
      const char* index_name = indexes_[i]->index_meta().name();
      int doc_delta = 0; // 文档总数在 UPDATE 时不变

      // 更新副本 A (TableMeta)
      table_meta_->update_index_stats(index_name, doc_delta, token_delta);
      // 更新副本 B (Index* 对象)
      indexes_[i]->index_meta().update_doc_stats(doc_delta, token_delta);
   }

  return RC::SUCCESS;
}