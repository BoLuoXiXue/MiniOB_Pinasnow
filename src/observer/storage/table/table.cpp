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
// Created by Meiyi & Wangyunlai on 2021/5/13.
//

#include <limits.h>
#include <string.h>
#include <algorithm>

#include "common/defs.h"
#include "common/lang/string.h"
#include "common/lang/span.h"
#include "common/lang/algorithm.h"
#include "common/log/log.h"
#include "common/global_context.h"
#include "common/type/lob_ref.h"
#include "storage/db/db.h"
#include "storage/buffer/disk_buffer_pool.h"
#include "storage/common/condition_filter.h"
#include "storage/common/meta_util.h"
#include "storage/index/bplus_tree_index.h"
#include "storage/index/index.h"
#include "storage/record/record_manager.h"
#include "storage/table/table.h"
#include "storage/trx/trx.h"
#include "storage/record/heap_record_scanner.h"
#include "storage/record/lsm_record_scanner.h"
#include "storage/table/heap_table_engine.h"
#include "storage/table/lsm_table_engine.h"
// 在 table.cpp 文件顶部添加 C++17 filesystem 头文件
#include <filesystem>

Table::~Table()
{
  if (lob_handler_ != nullptr) {
    delete lob_handler_;
    lob_handler_ = nullptr;
  }
}

RC Table::create(Db *db, int32_t table_id, const char *path, const char *name, const char *base_dir,
    span<const AttrInfoSqlNode> attributes, const vector<string> &primary_keys, StorageFormat storage_format, StorageEngine storage_engine)
{
  if (table_id < 0) {
    LOG_WARN("invalid table id. table_id=%d, table_name=%s", table_id, name);
    return RC::INVALID_ARGUMENT;
  }

  if (common::is_blank(name)) {
    LOG_WARN("Name cannot be empty");
    return RC::INVALID_ARGUMENT;
  }
  LOG_INFO("Begin to create table %s:%s", base_dir, name);

  if (attributes.size() == 0) {
    LOG_WARN("Invalid arguments. table_name=%s, attribute_count=%d", name, attributes.size());
    return RC::INVALID_ARGUMENT;
  }

  RC rc = RC::SUCCESS;

  // 创建表的元数据文件，使用 table_name.table记录一个表的元数据
  // 判断表文件是否已经存在
  int fd = ::open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
  if (fd < 0) {
    if (EEXIST == errno) {
      LOG_ERROR("Failed to create table file, it has been created. %s, EEXIST, %s", path, strerror(errno));
      return RC::SCHEMA_TABLE_EXIST;
    }
    LOG_ERROR("Create table file failed. filename=%s, errmsg=%d:%s", path, errno, strerror(errno));
    return RC::IOERR_OPEN;
  }

  close(fd);

  // 创建文件
  // 非 mvcc 事务模型，则 trx_fields 为空
  const vector<FieldMeta> *trx_fields = db->trx_kit().trx_fields();
  // 初始化表的元数据
  if ((rc = table_meta_.init(table_id, name, trx_fields, attributes, primary_keys, storage_format, storage_engine)) != RC::SUCCESS) {
    LOG_ERROR("Failed to init table meta. name:%s, ret:%d", name, rc);
    return rc;  // delete table file
  }

  fstream fs;
  fs.open(path, ios_base::out | ios_base::binary);
  if (!fs.is_open()) {
    LOG_ERROR("Failed to open file for write. file name=%s, errmsg=%s", path, strerror(errno));
    return RC::IOERR_OPEN;
  }

  // 记录元数据到文件中
  table_meta_.serialize(fs);
  fs.close();

  db_       = db;

  // 创建数据文件，写入文件头
  string             data_file = table_data_file(base_dir, name);
  BufferPoolManager &bpm       = db->buffer_pool_manager();
  rc                           = bpm.create_file(data_file.c_str());
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to create disk buffer pool of data file. file name=%s", data_file.c_str());
    return rc;
  }

  if (lob_handler_ == nullptr) {
    lob_handler_ = new LobFileHandler();
  }

  string lob_file = table_lob_file(base_dir, name);
  rc              = lob_handler_->create_file(lob_file.c_str());
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to create lob file. file name=%s", lob_file.c_str());
    return rc;
  }

  if (table_meta_.storage_engine() == StorageEngine::HEAP) {
    engine_ = make_unique<HeapTableEngine>(&table_meta_, db_, this);
  } else if (table_meta_.storage_engine() == StorageEngine::LSM) {
    engine_ = make_unique<LsmTableEngine>(&table_meta_, db_, this);
  } else {
    rc = RC::UNSUPPORTED;
    LOG_WARN("Unsupported storage engine type: %d", table_meta_.storage_engine());
    return rc;
  }
  // open 函数打开数据文件（将数据文件与 DiskBufferPool 关联并加载文件头页）并创建和初始化 record handler，并打开所有索引文件并将索引对象加入到 indexes_ 中
  rc = engine_->open();
  if (rc != RC::SUCCESS) {
    LOG_WARN("Failed to open table %s due to engine open failed.", data_file.c_str());
    return rc;
  }

  LOG_INFO("Successfully create table %s:%s", base_dir, name);
  return rc;
}

RC Table::open(Db *db, const char *meta_file, const char *base_dir)
{
  // 加载元数据文件
  fstream fs;
  string  meta_file_path = string(base_dir) + common::FILE_PATH_SPLIT_STR + meta_file;
  fs.open(meta_file_path, ios_base::in | ios_base::binary);
  if (!fs.is_open()) {
    LOG_ERROR("Failed to open meta file for read. file name=%s, errmsg=%s", meta_file_path.c_str(), strerror(errno));
    return RC::IOERR_OPEN;
  }
  if (table_meta_.deserialize(fs) < 0) {
    LOG_ERROR("Failed to deserialize table meta. file name=%s", meta_file_path.c_str());
    fs.close();
    return RC::INTERNAL;
  }
  fs.close();

  db_       = db;

  RC rc = RC::SUCCESS;

  if (lob_handler_ == nullptr) {
    lob_handler_ = new LobFileHandler();
  }

  string lob_file = table_lob_file(base_dir, table_meta_.name());
  rc              = lob_handler_->open_file(lob_file.c_str());
  if (rc == RC::FILE_NOT_EXIST) {
    rc = lob_handler_->create_file(lob_file.c_str());
  }
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to open lob file. file name=%s, rc=%d", lob_file.c_str(), rc);
    return rc;
  }

  if (table_meta_.storage_engine() == StorageEngine::HEAP) {
    engine_ = make_unique<HeapTableEngine>(&table_meta_, db_, this);
  }  else if (table_meta_.storage_engine() == StorageEngine::LSM) {
    engine_ = make_unique<LsmTableEngine>(&table_meta_, db_, this);
  } else {
    rc = RC::UNSUPPORTED;
    LOG_ERROR("Unsupported storage engine type: %d", table_meta_.storage_engine());
    return rc;
  }
  // 打开表存储引擎，包括打开数据文件，初始化记录处理和打开索引
  rc = engine_->open();
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to open table %s due to engine open failed.", base_dir);
    return rc;
  }

  return rc;
}

RC Table::insert_record(Record &record)
{
  return engine_->insert_record(record);
}

RC Table::insert_chunk(const Chunk& chunk)
{
  return engine_->insert_chunk(chunk);
}

RC Table::visit_record(const RID &rid, function<bool(Record &)> visitor)
{
  return engine_->visit_record(rid, visitor);
}

RC Table::update_record(const Record &old_record, Record &new_record, Trx *trx)
{
  return engine_->update_record(old_record, new_record, trx);
}

RC Table::insert_record_with_trx(Record &record, Trx *trx)
{
  return engine_->insert_record_with_trx(record, trx);
}
RC Table::delete_record_with_trx(const Record &record, Trx *trx)
{
  return engine_->delete_record_with_trx(record, trx);
}

RC Table::update_record_with_trx(const Record &old_record, const Record &new_record, Trx* trx)
{
  return engine_->update_record_with_trx(old_record, new_record, trx);
}

RC Table::get_record(const RID &rid, Record &record)
{
  return engine_->get_record(rid, record);
}

const char *Table::name() const { return table_meta_.name(); }

const TableMeta &Table::table_meta() const { return table_meta_; }

RC Table::make_record(int value_num, const Value *values, Record &record)
{
  RC rc = RC::SUCCESS;
  // 检查值的数量是否与表的字段数量匹配
  if (value_num + table_meta_.sys_field_num() != table_meta_.field_num()) {
    LOG_WARN("Input values don't match the table's schema, table name:%s", table_meta_.name());
    return RC::SCHEMA_FIELD_MISSING;
  }

  const int normal_field_start_index = table_meta_.sys_field_num();
  // 复制所有字段的值
  int   record_size = table_meta_.record_size();
  // Legacy table metadata might miss null-bitmap padding; cap allocation by real field footprint.
  int   required_size = 0;
  const int total_field_num = table_meta_.field_num();
  for (int idx = 0; idx < total_field_num; idx++) {
    const FieldMeta *meta = table_meta_.field(idx);
    if (meta != nullptr) {
      required_size = std::max(required_size, meta->offset() + meta->len());
    }
  }
  record_size = std::max(record_size, required_size);
  char *record_data = (char *)malloc(record_size);
  memset(record_data, 0, record_size);

  // 创建空值位图对象，以便在设置字段值时使用
  int user_field_num = table_meta_.field_num() - table_meta_.sys_field_num();
  common::Bitmap null_bitmap(record_data, user_field_num);

  for (int i = 0; i < value_num && OB_SUCC(rc); i++) {
    // 目前忽略不可见的系统字段，记录里的这些字段不在这里设置
    const FieldMeta *field = table_meta_.field(i + normal_field_start_index);
    const Value &    value = values[i];
    
    // 只有在字段允许为空的情况下，才设置 空值位图，如果字段不为空则空值位图保持默认的0值，表示非空
    if (value.is_null()) {
      if (!field->nullable()) {
        LOG_WARN("Field %s cannot be NULL", field->name());
        free(record_data);
        return RC::INVALID_ARGUMENT;
      }
      // 在空值位图中标记该字段为 NULL，不在 record 中存储具体的值，保持默认的0值
      null_bitmap.set_bit(i);
      // 向 record 中填充一个对应类型最小值，这样在索引项就能得到填充
      Value min_value;
      Value::get_min_value(field->type(), min_value, field->len());
      rc = set_value_to_record(record_data, min_value, field);
      if (OB_FAIL(rc)) {
        LOG_WARN("failed to set min value to record. table name:%s,field name:%s,value:%s ",
            table_meta_.name(), field->name(), value.to_string().c_str());
        break;
      }
    }
    // 类型不匹配则进行类型转换，但要注意空值不能转换
    else if (field->type() != value.attr_type()) {
      Value real_value;
      rc = Value::cast_to(value, field->type(), real_value);
      if (OB_FAIL(rc)) {
        LOG_WARN("failed to cast value. table name:%s,field name:%s,value:%s ",
            table_meta_.name(), field->name(), value.to_string().c_str());
        break;
      }
      rc = set_value_to_record(record_data, real_value, field);
    } else {
      rc = set_value_to_record(record_data, value, field);
    }
  }
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to make record. table name:%s", table_meta_.name());
    free(record_data);
    return rc;
  }

  record.set_data_owner(record_data, record_size);
  return RC::SUCCESS;
}

RC Table::set_value_to_record(char *record_data, const Value &value, const FieldMeta *field)
{
  if (field->type() == AttrType::TEXTS) {
    if (lob_handler_ == nullptr) {
      LOG_WARN("lob handler is not initialized when setting text field. table=%s field=%s",
          table_meta_.name(), field->name());
      return RC::INTERNAL;
    }

    string text_data = value.get_string();
    if (text_data.size() > TEXT_MAX_LENGTH) {
      LOG_WARN("text data exceeds maximum length. table=%s field=%s length=%zu", table_meta_.name(), field->name(),
          text_data.size());
    
      return RC::INVALID_ARGUMENT;
    }

    LobRef *lob_ref = reinterpret_cast<LobRef *>(record_data + field->offset());
    if (text_data.empty()) {
      *lob_ref = make_lob_ref(-1, 0);
      return RC::SUCCESS;
    }

    int64_t offset = 0;
    RC rc          = lob_handler_->insert_data(offset, static_cast<int64_t>(text_data.size()), text_data.data());
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to insert lob data. table=%s field=%s rc=%d", table_meta_.name(), field->name(), rc);
      return rc;
    }

    *lob_ref = make_lob_ref(offset, static_cast<uint32_t>(text_data.size()));
    return RC::SUCCESS;
  }

  size_t       copy_len = field->len();
  const size_t data_len = value.length();
  if (field->type() == AttrType::CHARS) {
    if (copy_len > data_len) {
      copy_len = data_len + 1;
    }
  }
  // 对于VECTOR类型，验证维度是否匹配
  if (field->type() == AttrType::VECTORS) {
    int expected_dimension = (field->len() - sizeof(int32_t)) / sizeof(float);
    int actual_dimension = value.get_vector_dimension();
    if (actual_dimension != expected_dimension) {
      LOG_WARN("Vector dimension mismatch. table=%s field=%s expected=%d actual=%d",
          table_meta_.name(), field->name(), expected_dimension, actual_dimension);
      return RC::INVALID_ARGUMENT;
    }
  }
  memcpy(record_data + field->offset(), value.data(), copy_len);
  return RC::SUCCESS;
}

RC Table::get_record_scanner(RecordScanner *&scanner, Trx *trx, ReadWriteMode mode)
{
  return engine_->get_record_scanner(scanner, trx, mode);
}

RC Table::get_chunk_scanner(ChunkFileScanner &scanner, Trx *trx, ReadWriteMode mode)
{
  return engine_->get_chunk_scanner(scanner, trx, mode);
}

// RC Table::create_index(Trx *trx, const std::vector<const FieldMeta *> &field_metas, const char *index_name, bool is_unique)
// {
//   return engine_->create_index(trx, field_metas, index_name, is_unique);
// }

RC Table::create_index(Trx *trx, const std::vector<const FieldMeta *> &field_metas, 
                       const char *index_name, bool is_unique,
                       IndexMeta::IndexType index_type = IndexMeta::IndexType::BTREE, const char *parser_name = "")
{
  return engine_->create_index(trx, field_metas, index_name, is_unique, index_type, parser_name);
}

RC Table::drop_index(Trx *trx, const char *index_name)
{
  if (engine_ == nullptr) {
    LOG_ERROR("Table engine is null when dropping index on table %s", table_meta_.name());
    return RC::INTERNAL;
  }
  return engine_->drop_index(trx, index_name);
}


RC Table::delete_record(const Record &record)
{
  return engine_->delete_record(record);
}

Index *Table::find_index(const char *index_name) const
{
  return engine_->find_index(index_name);
}
Index *Table::find_index_by_field(const char *field_name) const
{
  return engine_->find_index_by_field(field_name);
}

RC Table::sync()
{
  return engine_->sync();
}

// 将此函数的完整实现粘贴到 table.cpp 文件末尾的 } 之前
RC Table::drop_physical_files()
{
  RC rc = RC::SUCCESS;

  // 1. 委托给存储引擎删除其管理的文件（数据、索引等）
  if (engine_) {
    rc = engine_->drop_physical_files();
    if (rc != RC::SUCCESS) {
      LOG_WARN("Engine failed to drop its physical files for table '%s'.", name());
      // 即使失败，也继续尝试删除meta文件
    }
  }

  // 2. 删除 Table 类自己管理的元数据文件 (.meta)
  string meta_file_path = table_meta_file(db_->path().c_str(), name());
  if (std::filesystem::exists(meta_file_path)) {
    error_code ec;
    std::filesystem::remove(std::filesystem::path(meta_file_path), ec);
    if (ec) {
      LOG_ERROR("Failed to remove table meta file %s, error: %s", meta_file_path.c_str(), ec.message().c_str());
      rc = RC::FILE_REMOVE; // 更新返回码
    } else {
      LOG_INFO("Table meta file removed: %s", meta_file_path.c_str());
    }
  }

  // 3. 删除与表关联的 LOB 文件,因为LOB不进bfp直接在这里管理。
  if (db_ != nullptr) {
    string lob_file_path = table_lob_file(db_->path().c_str(), name());
    if (std::filesystem::exists(lob_file_path)) {
      RC lob_rc = RC::SUCCESS;
      if (lob_handler_ != nullptr) {
        lob_rc = lob_handler_->remove_file(lob_file_path.c_str());
      } else {
        error_code ec;
        std::filesystem::remove(std::filesystem::path(lob_file_path), ec);
        if (ec) {
          lob_rc = RC::FILE_REMOVE;
        }
      }

      if (lob_rc != RC::SUCCESS) {
        LOG_ERROR("Failed to remove lob file %s", lob_file_path.c_str());
        rc = RC::FILE_REMOVE;
      } else {
        LOG_INFO("Lob file removed: %s", lob_file_path.c_str());
      }
    }
  }
  
  return rc;
}

// 实现新的 LOB 感知翻译函数
RC Table::build_updated_record(const Record &old_record,
                                            const std::vector<std::pair<const FieldMeta*, Value>> &field_values,
                                            Record &new_record)
{
  RC rc = RC::SUCCESS;
  
  // 1. 复制旧记录的完整数据 (包括所有未更改的字段和 LobRef)
  rc = new_record.copy_data(old_record.data(), old_record.len());
  if (rc != RC::SUCCESS) {
    LOG_WARN("Failed to copy old record buffer during update build", "rc", strrc(rc));
    return rc;
  }
  new_record.set_rid(old_record.rid());

  // 2. 获取用户字段数量并初始化空值位图
  int            user_field_num = table_meta_.field_num() - table_meta_.sys_field_num();
  common::Bitmap null_bitmap(new_record.data(), user_field_num);

  // 3. 遍历需要更新的字段
  for (const auto& field_value_pair : field_values) {
    const FieldMeta* field = field_value_pair.first;
    const Value& value = field_value_pair.second;

    // 4. 处理 NULL 值
    if (value.is_null()) {
      // 4.1 检查字段是否允许为空
      if (!field->nullable()) {
        LOG_WARN("Field %s cannot be NULL", field->name());
        return RC::INVALID_ARGUMENT;
      }

      // 4.2 在空值位图中标记该字段为 NULL
      // field_id 用于定位空值位图中的位（用户字段从0开始）
      null_bitmap.set_bit(field->field_id());

      // 4.3 向 record 中填充一个对应类型最小值，这样索引项就能得到填充
      Value min_value;
      Value::get_min_value(field->type(), min_value, field->len());
      rc = set_value_to_record(new_record.data(), min_value, field);
      if (OB_FAIL(rc)) {
        LOG_WARN("failed to set min value to record. table name:%s, field name:%s",
            table_meta_.name(), field->name());
        return rc;
      }
    }
    // 5. 处理非 NULL 值
    else {
      // 5.1 清除空值位图对应位（设置为0，表示该字段非NULL）
      null_bitmap.clear_bit(field->field_id());
      // 类型不匹配则进行类型转换 (逻辑同 make_record)
      if (field->type() != value.attr_type()) {
        Value real_value;
        rc = Value::cast_to(value, field->type(), real_value);
        if (OB_FAIL(rc)) {
          LOG_WARN("failed to cast value during update build. field=%s", field->name());
          return rc;
        }
        rc = set_value_to_record(new_record.data(), real_value, field);
      } else {
        rc = set_value_to_record(new_record.data(), value, field);
      }
    }

    if (OB_FAIL(rc)) {
      LOG_WARN("failed to set value to record during update build", "field", field->name(), "rc", strrc(rc));
      return rc;
    }
  }

  return RC::SUCCESS;
}

// 相当与之前的 set_field 函数，只是使用 set_value_to_record 来将值写入记录，处理 LOB 字段
RC Table::set_field_value_to_record(Record &record, const FieldMeta *field, const Value &value)
{
  RC rc = RC::SUCCESS;
  
  // 获取用户字段数量并初始化空值位图
  int            user_field_num = table_meta_.field_num() - table_meta_.sys_field_num();
  common::Bitmap null_bitmap(record.data(), user_field_num);

  // 处理 NULL 值
  if (value.is_null()) {
    if (!field->nullable()) {
      LOG_WARN("Field %s cannot be NULL", field->name());
      return RC::INVALID_ARGUMENT;
    }

    // 2.2 设置空值位图对应位为1(表示该字段为NULL)
    // 这是通过 field_id 来定位空值位图中的位，因为 field_id 从 0 开始标识用户字段，系统隐藏列的 field_id 为负数
    null_bitmap.set_bit(field->field_id());
    // 2.3 清空字段数据区域(可选,保持数据清洁)
    //  使用最小值填充字段数据区域
    Value min_value;
    Value::get_min_value(field->type(), min_value, field->len());
    rc = set_value_to_record(record.data(), min_value, field);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to set min value to record. table name:%s, field name:%s",
          table_meta_.name(), field->name());
      return rc;
    }
  }
  // 处理非 NULL 值
  else {
      null_bitmap.clear_bit(field->field_id());
      rc = set_value_to_record(record.data(), value, field);
  }

  return rc;
}

RC Table::check_insert_fields(const vector<string> &field_names) const
{
  unordered_set<string> field_set(field_names.begin(), field_names.end());
  
  // 检查所有字段是否存在
  for (const string &field_name : field_names) {
    const FieldMeta *field_meta = table_meta_.field(field_name.c_str());
    if (field_meta == nullptr) {
      LOG_WARN("Field '%s' does not exist in table '%s'", field_name.c_str(), name());
      return RC::SCHEMA_FIELD_NOT_EXIST;
    }
  }
  
  // 检查未指定的字段是否可为 NULL
  for (int i = 0; i < table_meta_.field_num(); i++) {
    const FieldMeta *field_meta = table_meta_.field(i);
    if (!field_meta->visible()) {
      continue;
    }
    
    // 如果字段不在 field_names 中
    if (field_set.find(field_meta->name()) == field_set.end()) {
      if (!field_meta->nullable()) {
        LOG_WARN("Field '%s' cannot be NULL but is not specified in INSERT", field_meta->name());
        return RC::SCHEMA_FIELD_MISSING;
      }
    }
  }
  
  return RC::SUCCESS;
}
RC Table::rename(const string &new_name)
{
  string old_name_str = name();
  string base_dir_str = db_->path(); // 创建一个 base_dir 的本地副本
  const char* old_name = old_name_str.c_str();
  const char* base_dir = base_dir_str.c_str();
  
  error_code ec;

  // 1. 生成新旧文件名
  string old_meta_file = table_meta_file(base_dir, old_name);
  string new_meta_file = table_meta_file(base_dir, new_name.c_str());

  string old_data_file = table_data_file(base_dir, old_name);
  string new_data_file = table_data_file(base_dir, new_name.c_str());

  string old_lob_file = table_lob_file(base_dir, old_name);
  string new_lob_file = table_lob_file(base_dir, new_name.c_str());

  // 2. 重命名数据文件 (.data)
  std::filesystem::rename(old_data_file, new_data_file, ec);
  if (ec) {
    LOG_ERROR("Failed to rename table data file from %s to %s, error: %s",
              old_data_file.c_str(), new_data_file.c_str(), ec.message().c_str());
    return RC::IOERR_WRITE;
  }
  LOG_INFO("Table data file renamed to: %s", new_data_file.c_str());
  
  // 3. 重命名所有索引文件 (.index)
  for (int i = 0; i < table_meta_.index_num(); ++i) {
    const IndexMeta* index_meta = table_meta_.index(i);
    string old_index_file = table_index_file(base_dir, old_name, index_meta->name());
    string new_index_file = table_index_file(base_dir, new_name.c_str(), index_meta->name());
    
    std::filesystem::rename(old_index_file, new_index_file, ec);
    if (ec) {
      LOG_ERROR("Failed to rename index file from %s to %s, error: %s",
                old_index_file.c_str(), new_index_file.c_str(), ec.message().c_str());
      return RC::IOERR_WRITE;
    }
    LOG_INFO("Index file renamed to: %s", new_index_file.c_str());
  }

  // 4. 重命名 LOB 文件 (.lob)
  if (std::filesystem::exists(old_lob_file)) {
      // 4a. 关闭当前 LOB 句柄
      if (lob_handler_ != nullptr) {
          lob_handler_->close_file();
      }
      
      // 4b. 重命名物理文件
      std::filesystem::rename(old_lob_file, new_lob_file, ec);
      if (ec) {
          LOG_ERROR("Failed to rename table lob file from %s to %s, error: %s",
                    old_lob_file.c_str(), new_lob_file.c_str(), ec.message().c_str());
          // 注意：此时 LOB 句柄已关闭，但文件未重命名，状态不一致
          // 尝试重新打开旧文件句柄
          if (lob_handler_ != nullptr) lob_handler_->open_file(old_lob_file.c_str());
          return RC::IOERR_WRITE;
      }
      
      // 4c. 销毁旧的 handler，创建一个新的 handler
      // 这是为了绕过 PersistHandler  的 FILE_BOUND  限制
      if (lob_handler_ != nullptr) {
          delete lob_handler_;
      }
      lob_handler_ = new LobFileHandler();
      
      RC rc = lob_handler_->open_file(new_lob_file.c_str());
      if (rc != RC::SUCCESS) {
          LOG_ERROR("Failed to re-open lob handler for new file %s", new_lob_file.c_str());
          return rc;
      }
      LOG_INFO("Table lob file renamed to: %s", new_lob_file.c_str());
  }

  // 5. 更新内存中的 TableMeta 对象
  table_meta_.set_name(new_name);

  // 6. 将更新后的元数据写入新的元数据文件 (.table)
  fstream fs;
  fs.open(old_meta_file, ios_base::out | ios_base::binary | ios_base::trunc);
  if (!fs.is_open()) {
      LOG_ERROR("Failed to open meta file for write during rename: %s", old_meta_file.c_str());
      return RC::IOERR_OPEN;
  }
  table_meta_.serialize(fs);
  fs.close();

  // 7. 最后重命名元数据文件 (.table)
  std::filesystem::rename(old_meta_file, new_meta_file, ec);
  if (ec) {
      LOG_ERROR("Failed to rename table meta file from %s to %s, error: %s",
                old_meta_file.c_str(), new_meta_file.c_str(), ec.message().c_str());
      return RC::IOERR_WRITE;
  }
  LOG_INFO("Table meta file renamed to: %s", new_meta_file.c_str());

  return RC::SUCCESS;
}