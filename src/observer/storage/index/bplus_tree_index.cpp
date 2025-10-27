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
  record_offsets_.clear();
  attr_length_ = 0;
  field_offsets_.reserve(field_metas.size());
  field_lengths_.reserve(field_metas.size());
  record_offsets_.reserve(field_metas.size());
  for (const FieldMeta *meta : field_metas) {
    field_offsets_.push_back(attr_length_);
    field_lengths_.push_back(meta->len());
    record_offsets_.push_back(meta->offset());
    attr_length_ += meta->len();
  }
  field_metas_.clear();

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
  record_offsets_.clear();
  attr_length_ = 0;
  field_offsets_.reserve(field_metas.size());
  field_lengths_.reserve(field_metas.size());
  record_offsets_.reserve(field_metas.size());
  for (const FieldMeta *meta : field_metas) {
    field_offsets_.push_back(attr_length_);
    field_lengths_.push_back(meta->len());
    record_offsets_.push_back(meta->offset());
    attr_length_ += meta->len();
  }
  field_metas_.clear();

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

RC BplusTreeIndex::insert_entry(const char *record, const RID *rid)
{
  std::vector<char> key_buffer(attr_length_);
  build_key_buffer(record, key_buffer);

  if (index_meta_.unique()) {
    std::list<RID> existing_rids;
    RC             check_rc = index_handler_.get_entry(key_buffer.data(), attr_length_, existing_rids);
    if (OB_FAIL(check_rc)) {
      LOG_WARN("failed to probe existing entries for unique index. index=%s rc=%s",
          index_meta_.name(), strrc(check_rc));
      return check_rc;
    }
    for (const RID &existing_rid : existing_rids) {
      if (existing_rid != *rid) {
        return RC::RECORD_DUPLICATE_KEY;
      }
    }
  }
  return index_handler_.insert_entry(key_buffer.data(), rid);
}

RC BplusTreeIndex::delete_entry(const char *record, const RID *rid)
{
  std::vector<char> key_buffer(attr_length_);
  build_key_buffer(record, key_buffer);
  return index_handler_.delete_entry(key_buffer.data(), rid);
}

IndexScanner *BplusTreeIndex::create_scanner(
    const char *left_key, int left_len, bool left_inclusive, const char *right_key, int right_len, bool right_inclusive)
{
  BplusTreeIndexScanner *index_scanner = new BplusTreeIndexScanner(index_handler_);
  RC rc = index_scanner->open(left_key, left_len, left_inclusive, right_key, right_len, right_inclusive);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to open index scanner. rc=%d:%s", rc, strrc(rc));
    delete index_scanner;
    return nullptr;
  }
  return index_scanner;
}

RC BplusTreeIndex::sync() { return index_handler_.sync(); }

void BplusTreeIndex::build_key_buffer(const char *record, std::vector<char> &buffer) const
{
  if (buffer.size() != static_cast<size_t>(attr_length_)) {
    buffer.resize(attr_length_);
  }

  for (size_t i = 0; i < field_offsets_.size(); i++) {
    const int dest_offset = field_offsets_[i];
    const int len         = field_lengths_[i];
    const int src_offset  = record_offsets_[i];
    memcpy(buffer.data() + dest_offset, record + src_offset, len);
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
