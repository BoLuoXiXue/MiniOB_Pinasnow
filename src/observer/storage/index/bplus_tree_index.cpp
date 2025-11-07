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
// Created by wangyunlai.wyl on 2021/5/19.
//

#include "storage/index/bplus_tree_index.h"
#include "common/log/log.h"
#include "storage/table/table.h"
#include "storage/db/db.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <list>

BplusTreeIndex::~BplusTreeIndex() noexcept { close(); }

namespace {

std::vector<AttrType> collect_attr_types(const std::vector<const FieldMeta *> &field_metas)
{
  std::vector<AttrType> types;
  types.reserve(field_metas.size());
  for (const FieldMeta *meta : field_metas) {
    types.push_back(meta->type());
  }
  return types;
}

std::vector<int32_t> collect_attr_lengths(const std::vector<const FieldMeta *> &field_metas)
{
  std::vector<int32_t> lengths;
  lengths.reserve(field_metas.size());
  for (const FieldMeta *meta : field_metas) {
    lengths.push_back(meta->len());
  }
  return lengths;
}

}  // namespace

RC BplusTreeIndex::create(Table *table,
    const char *file_name,
    const IndexMeta &index_meta,
    const std::vector<const FieldMeta *> &field_metas)
{
  if (inited_) {
    LOG_WARN("Failed to create index due to the index has been created before. file_name:%s, index:%s",
        file_name, index_meta.name());
    return RC::RECORD_OPENNED;
  }

  RC rc = Index::init(index_meta, field_metas);
  if (rc != RC::SUCCESS) {
    LOG_WARN("Failed to init index base meta. index=%s", index_meta.name());
    return rc;
  }

  field_offsets_.clear();
  field_lengths_.clear();
  attr_length_ = 0;
  field_offsets_.reserve(field_metas.size());
  field_lengths_.reserve(field_metas.size());
  for (const FieldMeta *meta : field_metas) {
    field_offsets_.push_back(attr_length_);
    field_lengths_.push_back(meta->len());
    attr_length_ += meta->len();
  }

  BufferPoolManager &bpm       = table->db()->buffer_pool_manager();
  const auto         attr_types   = collect_attr_types(field_metas);
  const auto         attr_lengths = collect_attr_lengths(field_metas);

  rc = index_handler_.create(table->db()->log_handler(), bpm, file_name, attr_types, attr_lengths);
  if (RC::SUCCESS != rc) {
    LOG_WARN("Failed to create index_handler, file_name:%s, index:%s, rc:%s",
        file_name, index_meta.name(), strrc(rc));
    return rc;
  }

  inited_ = true;
  table_  = table;
  LOG_INFO("Successfully create index, file_name:%s, index:%s", file_name, index_meta.name());
  return RC::SUCCESS;
}

RC BplusTreeIndex::open(Table *table,
    const char *file_name,
    const IndexMeta &index_meta,
    const std::vector<const FieldMeta *> &field_metas)
{
  if (inited_) {
    LOG_WARN("Failed to open index due to the index has been inited before. file_name:%s, index:%s",
        file_name, index_meta.name());
    return RC::RECORD_OPENNED;
  }

  RC rc = Index::init(index_meta, field_metas);
  if (rc != RC::SUCCESS) {
    LOG_WARN("Failed to init index base meta while opening. index=%s", index_meta.name());
    return rc;
  }

  field_offsets_.clear();
  field_lengths_.clear();
  attr_length_ = 0;
  field_offsets_.reserve(field_metas.size());
  field_lengths_.reserve(field_metas.size());
  for (const FieldMeta *meta : field_metas) {
    field_offsets_.push_back(attr_length_);
    field_lengths_.push_back(meta->len());
    attr_length_ += meta->len();
  }

  BufferPoolManager &bpm = table->db()->buffer_pool_manager();
  rc = index_handler_.open(table->db()->log_handler(), bpm, file_name);
  if (RC::SUCCESS != rc) {
    LOG_WARN("Failed to open index_handler, file_name:%s, index:%s, rc:%s",
        file_name, index_meta.name(), strrc(rc));
    return rc;
  }

  inited_ = true;
  table_  = table;
  LOG_INFO("Successfully open index, file_name:%s, index:%s", file_name, index_meta.name());
  return RC::SUCCESS;
}

RC BplusTreeIndex::close()
{
  if (inited_) {
    LOG_INFO("Begin to close index, index:%s", index_meta_.name());
    index_handler_.close();
    inited_ = false;
  }
  LOG_INFO("Successfully close index.");
  return RC::SUCCESS;
}

RC BplusTreeIndex::insert_entry(const char *record, const RID *rid, int &docLength)
{
  docLength = 0; // B+ 树索引没有 docLength 概念

  std::vector<char> key_buffer(attr_length_);
  build_key_buffer(record, key_buffer);

  // 对于唯一索引，在插入前检查该键是否已存在
  if (index_meta_.is_unique()) {
    // 新增：如果键值包含 NULL，则不进行唯一性检查
    // 但仍然要插入索引，以支持索引扫描
    if (!contains_null_in_key(record)) {
      std::list<RID> existing_rids;
      RC             rc = index_handler_.get_entry(key_buffer.data(), attr_length_, existing_rids);

      if (rc == RC::SUCCESS && !existing_rids.empty()) {
        // 如果找到已存在的键，返回重复键错误
        LOG_TRACE("Duplicate key found in unique index %s", index_meta_.name());
        return RC::RECORD_DUPLICATE_KEY;
      } else if (rc != RC::SUCCESS && rc != RC::RECORD_NOT_EXIST) {
        // 查询过程中出错
        return rc;
      }
    } else {
      LOG_TRACE("Skip unique check for NULL key in index %s", index_meta_.name());
    }
  }

  // 即使键值包含 NULL，也仍然要插入
  return index_handler_.insert_entry(key_buffer.data(), rid);
}

RC BplusTreeIndex::delete_entry(const char *record, const RID *rid, int &docLength)
{
  docLength = 0; // B+ 树索引没有 docLength 概念

  std::vector<char> key_buffer(attr_length_);
  build_key_buffer(record, key_buffer);
  return index_handler_.delete_entry(key_buffer.data(), rid);
}

IndexScanner *BplusTreeIndex::create_scanner(
    const char *left_key, int left_len, bool left_inclusive, const char *right_key, int right_len, bool right_inclusive)
{
  BplusTreeIndexScanner *index_scanner = new BplusTreeIndexScanner(index_handler_);

  std::vector<char> left_key_buffer;
  std::vector<char> right_key_buffer;
  const char       *expanded_left_key  = left_key;
  const char       *expanded_right_key = right_key;
  int               expanded_left_len  = left_len;
  int               expanded_right_len = right_len;

  if (left_key != nullptr && left_len > 0) {
    if (!expand_scan_key(left_key, left_len, true /*is_left_bound*/, left_key_buffer, expanded_left_key, expanded_left_len)) {
      delete index_scanner;
      return nullptr;
    }
  }

  if (right_key != nullptr && right_len > 0) {
    if (!expand_scan_key(right_key, right_len, false /*is_left_bound*/, right_key_buffer, expanded_right_key, expanded_right_len)) {
      delete index_scanner;
      return nullptr;
    }
  }

  RC rc = index_scanner->open(expanded_left_key,
      expanded_left_len,
      left_inclusive,
      expanded_right_key,
      expanded_right_len,
      right_inclusive);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to open index scanner. rc=%d:%s", rc, strrc(rc));
    delete index_scanner;
    return nullptr;
  }
  return index_scanner;
}

RC BplusTreeIndex::sync() { return index_handler_.sync(); }

bool BplusTreeIndex::expand_scan_key(const char *key,
    int key_len,
    bool is_left_bound,
    std::vector<char> &buffer,
    const char *&expanded_key,
    int &expanded_len) const
{
  if (key_len <= 0 || key == nullptr) {
    expanded_key = nullptr;
    expanded_len = 0;
    return true;
  }

  if (key_len == attr_length_) {
    expanded_key = key;
    expanded_len = key_len;
    return true;
  }

  if (key_len > attr_length_) {
    LOG_WARN("invalid scan key length. key_len=%d, attr_length=%d", key_len, attr_length_);
    return false;
  }

  int    consumed = 0;
  size_t column_index = 0;
  while (column_index < field_lengths_.size() && consumed < key_len) {
    const int      column_len  = field_lengths_[column_index];
    const AttrType column_type = field_metas_[column_index]->type();
    if (consumed + column_len > key_len) {
      if (column_type == AttrType::CHARS) {
        consumed = key_len;
        column_index++;
        break;
      }

      LOG_WARN("scan key length does not align with column boundaries. key_len=%d, consumed=%d, column_len=%d",
          key_len,
          consumed,
          column_len);
      return false;
    }
    consumed += column_len;
    column_index++;
  }

  if (consumed != key_len) {
    LOG_WARN("failed to consume all key bytes. key_len=%d, consumed=%d", key_len, consumed);
    return false;
  }

  buffer.assign(attr_length_, 0);
  memcpy(buffer.data(), key, key_len);

  for (size_t idx = column_index; idx < field_metas_.size(); ++idx) {
    char *slot = buffer.data() + field_offsets_[idx];
    write_bound_value(*field_metas_[idx], is_left_bound, slot);
  }

  expanded_key = buffer.data();
  expanded_len = attr_length_;
  return true;
}

void BplusTreeIndex::write_bound_value(const FieldMeta &field_meta, bool is_left_bound, char *dest) const
{
  const int len = field_meta.len();
  switch (field_meta.type()) {
    case AttrType::INTS:
    case AttrType::DATES: {
      const int32_t value = is_left_bound ? std::numeric_limits<int32_t>::min() : std::numeric_limits<int32_t>::max();
      memcpy(dest, &value, std::min<int>(len, sizeof(value)));
      if (len > static_cast<int>(sizeof(value))) {
        const char pad = value < 0 ? static_cast<char>(0xFF) : 0x00;
        memset(dest + sizeof(value), pad, len - sizeof(value));
      }
      break;
    }
    case AttrType::FLOATS: {
      const float value = is_left_bound ? std::numeric_limits<float>::lowest() : std::numeric_limits<float>::max();
      memcpy(dest, &value, std::min<int>(len, sizeof(value)));
      if (len > static_cast<int>(sizeof(value))) {
        const char pad = value < 0 ? static_cast<char>(0xFF) : 0x00;
        memset(dest + sizeof(value), pad, len - sizeof(value));
      }
      break;
    }
    case AttrType::BOOLEANS: {
      const int32_t value = is_left_bound ? 0 : 1;
      memcpy(dest, &value, std::min<int>(len, static_cast<int>(sizeof(value))));
      if (len > static_cast<int>(sizeof(value))) {
        memset(dest + sizeof(value), 0, len - sizeof(value));
      }
      break;
    }
    case AttrType::CHARS: {
      memset(dest, is_left_bound ? 0x00 : static_cast<char>(0xFF), len);
      break;
    }
    default: {
      memset(dest, is_left_bound ? 0x00 : static_cast<char>(0xFF), len);
      break;
    }
  }
}

void BplusTreeIndex::build_key_buffer(const char *record, std::vector<char> &buffer) const
{
  if (buffer.size() != static_cast<size_t>(attr_length_)) {
    buffer.resize(attr_length_);
  }

  for (size_t i = 0; i < field_metas_.size(); i++) {
    const FieldMeta *field_meta = field_metas_[i];
    const int        offset     = field_offsets_[i];
    const int        len        = field_lengths_[i];
    memcpy(buffer.data() + offset, record + field_meta->offset(), len);
  }
}

////////////////////////////////////////////////////////////////////////////////
BplusTreeIndexScanner::BplusTreeIndexScanner(BplusTreeHandler &tree_handler) : tree_scanner_(tree_handler) {}

BplusTreeIndexScanner::~BplusTreeIndexScanner() noexcept { tree_scanner_.close(); }

RC BplusTreeIndexScanner::open(
    const char *left_key, int left_len, bool left_inclusive, const char *right_key, int right_len, bool right_inclusive)
{
  return tree_scanner_.open(left_key, left_len, left_inclusive, right_key, right_len, right_inclusive);
}

RC BplusTreeIndexScanner::next_entry(RID *rid) { return tree_scanner_.next_entry(*rid); }

RC BplusTreeIndexScanner::destroy()
{
  delete this;
  return RC::SUCCESS;
}

RC BplusTreeIndex::get_entry(const char *key, int key_len, std::list<RID> &rids)
{
  if (!inited_) {
    return RC::FILE_NOT_OPENED;
  }
  // 直接调用B+树处理器的get_entry方法
  return index_handler_.get_entry(key, key_len, rids);
}

RC BplusTreeIndex::check_unique_conflict(const Record &new_record, const Record &old_record)
{
  // 1. 如果当前索引不是唯一索引，则永远不会有冲突。
  if (!index_meta_.is_unique()) {
    return RC::SUCCESS;
  }

  // 新增：如果新记录的键值包含 NULL，则不会有冲突，因为 NULL 值不参与唯一性约束
  if (contains_null_in_key(new_record.data())) {
    LOG_TRACE("New key contains NULL, skip unique check for index %s", index_meta_.name());
    return RC::SUCCESS;
  }

  // 2. 从更新后的记录(new_record)中构建出索引键。
  //    这里我们复用已有的私有辅助函数 build_key_buffer。
  std::vector<char> key_buffer(attr_length_);
  build_key_buffer(new_record.data(), key_buffer);

  // 3. 使用构建出的键去索引中查找，看是否存在对应的条目。
  std::list<RID> existing_rids;
  RC rc = index_handler_.get_entry(key_buffer.data(), attr_length_, existing_rids);

  if (rc == RC::RECORD_NOT_EXIST) {
    // 4. 如果键不存在，说明可以安全地更新，没有冲突。
    return RC::SUCCESS;
  } else if (rc == RC::SUCCESS) {
    // 5. 如果键确实存在，需要进行关键判断：
    //    这个已存在的键是属于另一条记录（真正的冲突），
    //    还是仅仅属于我们正在更新的这一条记录（不是冲突）。

    if (existing_rids.empty()) {
      // 这种情况不应该发生（成功但列表为空），但作为防御性编程，我们返回成功。
      return RC::SUCCESS;
    }

    // 检查找到的RID列表。
    // 只要列表中存在一个不等于 old_record.rid() 的RID，就意味着
    // new_record 的键与一个“外部”记录冲突了。
    for (const auto& rid : existing_rids) {
      if (rid != old_record.rid()) {
        LOG_TRACE("Unique key conflict detected. New key conflicts with another existing record.", "index", index_meta_.name());
        return RC::RECORD_DUPLICATE_KEY; // 发现冲突！
      }
    }

    // 如果列表中的所有RID都等于 old_record.rid()，说明新键只是和自己“冲突”，这是允许的。
    // (例如 UPDATE t SET a2 = 10 WHERE a1 = 3;  -- a1是唯一键，值未变)
    return RC::SUCCESS;

  } else {
    // 6. 如果在查找过程中发生了其他错误，直接将错误返回。
    LOG_WARN("Error occurred during unique key check.", "rc", strrc(rc));
    return rc;
  }
}

/**
 * @brief 检查记录中索引字段是否包含 NULL 值
 * @param record 记录数据
 * @return true 如果任何索引字段为 NULL
 */
bool BplusTreeIndex::contains_null_in_key(const char *record) const
{
  if (!table_) {
    return false;
  }

  const TableMeta &table_meta = table_->table_meta();

  // 检查索引的每个字段
  for (const FieldMeta *field_meta : field_metas_) {
    // 如果字段不允许 NULL，则跳过检查
    if (!field_meta->nullable()) {
      continue;
    }

    // 检查该字段的 NULL 位图
    common::Bitmap null_bitmap(const_cast<char *>(record), table_meta.field_num());
    if (null_bitmap.get_bit(field_meta->field_id())) {
      // 该字段为 NULL
      return true;
    }
  }

  return false;
}