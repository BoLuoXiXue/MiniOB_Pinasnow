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
// Created by Wangyunlai on 2021/5/12.
//

#pragma once

#include <vector>

#include "common/sys/rc.h"
#include "common/lang/string.h"

class TableMeta;
class FieldMeta;

namespace Json {
class Value;
}  // namespace Json

/**
 * @brief 描述一个索引
 * @ingroup Index
 * @details 一个索引包含了表的哪些字段，索引的名称等。
 * 如果以后实现了多种类型的索引，还需要记录索引的类型，对应类型的一些元数据等
 */
class IndexMeta
{
public:
  // 定义索引类型
  enum class IndexType {
    BTREE,
    FULLTEXT
  };

  IndexMeta() = default;

  // RC init(const char *name, const std::vector<const FieldMeta *> &fields, bool is_unique = false);
  // 更新 init 签名以包含新类型
  RC init(const char *name, const std::vector<const FieldMeta *> &fields, bool is_unique = false,
          IndexType index_type = IndexType::BTREE, const char *parser_name = "");
  RC init(const char *name, const FieldMeta &field, bool is_unique = false);
  RC init(const char *name, const FieldMeta &field);
  // void set_field(const string &new_field_name);

public:
  const char *name() const;
  const char *field() const;
  const std::vector<std::string> &fields() const { return fields_; }
  int field_count() const { return static_cast<int>(fields_.size()); }
  bool is_unique() const { return is_unique_; }
  IndexType index_type() const { return index_type_; }
  const string& parser_name() const { return parser_name_; }

  // --- BM25 统计信息 ---
  uint64_t get_total_doc_count() const { return total_doc_count_; }
  double get_avg_doc_length() const;
  void set_doc_stats(uint64_t total_docs, uint64_t total_tokens);
  void update_doc_stats(int doc_delta, int64_t token_delta);
  
  // 用于alter table 修改字段名时同步修改索引元数据
  void rename_field(const string &old_name, const string &new_name);

  void desc(ostream &os) const;

public:
  void      to_json(Json::Value &json_value) const;
  static RC from_json(const TableMeta &table, const Json::Value &json_value, IndexMeta &index);

protected:
  string                  name_;    // index's name
  std::vector<std::string> fields_; // ordered list of field names
  bool                    is_unique_ = false; // whether this is a unique index
  IndexType               index_type_ = IndexType::BTREE; // 索引类型
  string                  parser_name_; // 解析器名称 (e.g., "jieba")

  // --- BM25 统计字段 ---
  uint64_t total_doc_count_ = 0;   // (N) 总文档数
  uint64_t total_token_count_ = 0; // (Sum of |D|) 用于计算 avgdl
};
