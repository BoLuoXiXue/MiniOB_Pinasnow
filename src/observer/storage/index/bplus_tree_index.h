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

#pragma once

#include <vector>

#include "storage/index/bplus_tree.h"
#include "storage/index/index.h"

/**
 * @brief B+树索引
 * @ingroup Index
 */
class BplusTreeIndex : public Index
{
public:
  BplusTreeIndex() = default;
  virtual ~BplusTreeIndex() noexcept;

  RC create(Table *table,
    const char *file_name,
    const IndexMeta &index_meta,
    const std::vector<const FieldMeta *> &field_metas) override;
  RC open(Table *table,
    const char *file_name,
    const IndexMeta &index_meta,
    const std::vector<const FieldMeta *> &field_metas) override;
  RC close();

  RC insert_entry(const char *record, const RID *rid, int &docLength) override;
  RC delete_entry(const char *record, const RID *rid, int &docLength) override;
  RC get_entry(const char *key, int key_len, std::list<RID> &rids) override;

  RC check_unique_conflict(const Record &new_record, const Record &old_record) override;

  /**
   * 扫描指定范围的数据
   */
  IndexScanner *create_scanner(const char *left_key, int left_len, bool left_inclusive, const char *right_key,
      int right_len, bool right_inclusive) override;

  RC sync() override;
  
  // 从 private 改为 public，以便 UpdatePhysicalOperator 可以调用它来构建用于内部检查的键
  void build_key_buffer(const char *record, std::vector<char> &buffer) const;

  // 通过空值位图检查记录中索引字段是否包含 NULL，如果包含则返回 true
  bool contains_null_in_key(const char *record) const;

private:
  bool expand_scan_key(const char *key,
      int key_len,
      bool is_left_bound,
      std::vector<char> &buffer,
      const char *&expanded_key,
      int &expanded_len) const;
  void write_bound_value(const FieldMeta &field_meta, bool is_left_bound, char *dest) const;

  bool             inited_ = false;
  Table           *table_  = nullptr;
  BplusTreeHandler index_handler_;
  int32_t          attr_length_ = 0;
  std::vector<int32_t> field_offsets_;
  std::vector<int32_t> field_lengths_;
};

/**
 * @brief B+树索引扫描器
 * @ingroup Index
 */
class BplusTreeIndexScanner : public IndexScanner
{
public:
  BplusTreeIndexScanner(BplusTreeHandler &tree_handle);
  ~BplusTreeIndexScanner() noexcept override;

  RC next_entry(RID *rid) override;
  RC destroy() override;

  RC open(const char *left_key, int left_len, bool left_inclusive, const char *right_key, int right_len,
      bool right_inclusive);

private:
  BplusTreeScanner tree_scanner_;
};
