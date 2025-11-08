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
// Created by Wangyunlai.wyl on 2021/5/18.
//

#include "storage/index/index_meta.h"
#include "common/lang/string.h"
#include "common/log/log.h"
#include "storage/field/field_meta.h"
#include "storage/table/table_meta.h"
#include "json/json.h"

const static Json::StaticString FIELD_NAME("name");
const static Json::StaticString FIELD_FIELD_NAME("field_name");
const static Json::StaticString FIELD_FIELDS_ARRAY("fields");
const static Json::StaticString FIELD_IS_UNIQUE("is_unique");
const static Json::StaticString FIELD_INDEX_TYPE("index_type");
const static Json::StaticString FIELD_PARSER_NAME("parser_name");
const static Json::StaticString FIELD_TOTAL_DOC_COUNT("total_doc_count");
const static Json::StaticString FIELD_TOTAL_TOKEN_COUNT("total_token_count");

// RC IndexMeta::init(const char *name, const std::vector<const FieldMeta *> &fields, bool is_unique)
RC IndexMeta::init(const char *name, const std::vector<const FieldMeta *> &fields, bool is_unique,
                   IndexType index_type, const char *parser_name)
{
  if (common::is_blank(name)) {
    LOG_ERROR("Failed to init index, name is empty.");
    return RC::INVALID_ARGUMENT;
  }

  if (fields.empty()) {
    LOG_ERROR("Failed to init index meta, fields is empty. index=%s", name);
    return RC::INVALID_ARGUMENT;
  }

  name_ = name;
  is_unique_ = is_unique;
  index_type_ = index_type;
  parser_name_ = (parser_name == nullptr) ? "" : parser_name;
  fields_.clear();
  fields_.reserve(fields.size());
  for (const FieldMeta *field : fields) {
    if (field == nullptr) {
      LOG_ERROR("Invalid field meta when init index meta. index=%s", name);
      return RC::INVALID_ARGUMENT;
    }
    fields_.emplace_back(field->name());
  }
  return RC::SUCCESS;
}

RC IndexMeta::init(const char *name, const FieldMeta &field, bool is_unique)
{
  std::vector<const FieldMeta *> metas = {&field};
  return init(name, metas, is_unique);
}

void IndexMeta::to_json(Json::Value &json_value) const
{
  json_value[FIELD_NAME]       = name_;
  json_value[FIELD_IS_UNIQUE]  = is_unique_;
  json_value[FIELD_INDEX_TYPE] = static_cast<int>(index_type_);
  json_value[FIELD_PARSER_NAME] = parser_name_;

  // --- 序列化 BM25 统计 ---
  json_value[FIELD_TOTAL_DOC_COUNT] = static_cast<Json::UInt64>(total_doc_count_);
  json_value[FIELD_TOTAL_TOKEN_COUNT] = static_cast<Json::UInt64>(total_token_count_);
  if (!fields_.empty()) {
    json_value[FIELD_FIELD_NAME] = fields_.front();
    Json::Value field_array(Json::arrayValue);
    for (const auto &field_name : fields_) {
      field_array.append(field_name);
    }
    json_value[FIELD_FIELDS_ARRAY] = std::move(field_array);
  }
}

RC IndexMeta::from_json(const TableMeta &table, const Json::Value &json_value, IndexMeta &index)
{
  const Json::Value &name_value  = json_value[FIELD_NAME];
  const Json::Value &field_value = json_value[FIELD_FIELD_NAME];
  const Json::Value &fields_array = json_value[FIELD_FIELDS_ARRAY];
  const Json::Value &is_unique_value = json_value[FIELD_IS_UNIQUE];
  const Json::Value &index_type_value = json_value[FIELD_INDEX_TYPE];
  const Json::Value &parser_name_value = json_value[FIELD_PARSER_NAME];
  const Json::Value &total_doc_count_value = json_value[FIELD_TOTAL_DOC_COUNT];
  const Json::Value &total_token_count_value = json_value[FIELD_TOTAL_TOKEN_COUNT];
  
  if (!name_value.isString()) {
    LOG_ERROR("Index name is not a string. json value=%s", name_value.toStyledString().c_str());
    return RC::INTERNAL;
  }

  bool is_unique = false;
  if (is_unique_value.isBool()) {
    is_unique = is_unique_value.asBool();
  }

  IndexType index_type = IndexType::BTREE; // 默认 B+ 树
  if (index_type_value.isInt()) {
    index_type = static_cast<IndexType>(index_type_value.asInt());
  }

  string parser_name = "";
  if (parser_name_value.isString()) {
    parser_name = parser_name_value.asString();
  }

  // --- 新增：反序列化 BM25 统计 ---
  uint64_t total_doc_count = 0;
  if (total_doc_count_value.isUInt64()) {
    total_doc_count = total_doc_count_value.asUInt64();
  }
  uint64_t total_token_count = 0;
  if (total_token_count_value.isUInt64()) {
    total_token_count = total_token_count_value.asUInt64();
  }

  std::vector<const FieldMeta *> field_metas;

  if (fields_array.isArray() && !fields_array.empty()) {
    field_metas.reserve(fields_array.size());
    for (const auto &field_name_node : fields_array) {
      if (!field_name_node.isString()) {
        LOG_ERROR("Field name of index [%s] is not a string. json value=%s",
            name_value.asCString(), field_name_node.toStyledString().c_str());
        return RC::INTERNAL;
      }
      const FieldMeta *field = table.field(field_name_node.asCString());
      if (nullptr == field) {
        LOG_ERROR("Deserialize index [%s]: no such field: %s", name_value.asCString(), field_name_node.asCString());
        return RC::SCHEMA_FIELD_MISSING;
      }
      field_metas.push_back(field);
    }
  } else {
    if (!field_value.isString()) {
      LOG_ERROR("Field name of index [%s] is not a string. json value=%s",
          name_value.asCString(), field_value.toStyledString().c_str());
      return RC::INTERNAL;
    }

    const FieldMeta *field = table.field(field_value.asCString());
    if (nullptr == field) {
      LOG_ERROR("Deserialize index [%s]: no such field: %s", name_value.asCString(), field_value.asCString());
      return RC::SCHEMA_FIELD_MISSING;
    }
    field_metas.push_back(field);
  }

  RC rc = index.init(name_value.asCString(), field_metas, is_unique, index_type, parser_name.c_str());
  if (rc == RC::SUCCESS) {
      index.set_doc_stats(total_doc_count, total_token_count);
  }
  return rc;
}

const char *IndexMeta::name() const { return name_.c_str(); }

// --- BM25 统计方法实现 ---
double IndexMeta::get_avg_doc_length() const
{
  if (total_doc_count_ == 0) {
    return 0.0;
  }
  return static_cast<double>(total_token_count_) / static_cast<double>(total_doc_count_);
}

void IndexMeta::set_doc_stats(uint64_t total_docs, uint64_t total_tokens)
{
    total_doc_count_ = total_docs;
    total_token_count_ = total_tokens;
}

void IndexMeta::update_doc_stats(int doc_delta, int64_t token_delta)
{
    total_doc_count_ += doc_delta;
    total_token_count_ += token_delta;
}

const char *IndexMeta::field() const
{
  if (fields_.empty()) {
    return nullptr;
  }
  return fields_.front().c_str();
}

void IndexMeta::desc(ostream &os) const
{
  os << "index name=" << name_;
  if (is_unique_) {
    os << " (unique)";
  }
  os << ", fields=";
  for (size_t i = 0; i < fields_.size(); i++) {
    if (i != 0) {
      os << ",";
    }
    os << fields_[i];
  }
}

// 用于 alter table, 修改字段名时同步修改索引元数据
void IndexMeta::rename_field(const string &old_name, const string &new_name)
{
  for (auto &field_name : fields_) { // 由于题目中 alter table 一次只修改一个字段名，所以这里直接替换后返回
    if (field_name == old_name) {
      field_name = new_name;
    }
  }
}