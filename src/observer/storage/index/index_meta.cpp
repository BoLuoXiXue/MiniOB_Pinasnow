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
const static Json::StaticString FIELD_UNIQUE("unique");

RC IndexMeta::init(const char *name, const std::vector<const FieldMeta *> &fields, bool unique)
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
  unique_ = unique;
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

RC IndexMeta::init(const char *name, const FieldMeta &field, bool unique)
{
  std::vector<const FieldMeta *> metas = {&field};
  return init(name, metas, unique);
}

void IndexMeta::to_json(Json::Value &json_value) const
{
  json_value[FIELD_NAME]       = name_;
  if (!fields_.empty()) {
    json_value[FIELD_FIELD_NAME] = fields_.front();
    Json::Value field_array(Json::arrayValue);
    for (const auto &field_name : fields_) {
      field_array.append(field_name);
    }
    json_value[FIELD_FIELDS_ARRAY] = std::move(field_array);
  }
  json_value[FIELD_UNIQUE] = unique_;
}

RC IndexMeta::from_json(const TableMeta &table, const Json::Value &json_value, IndexMeta &index)
{
  const Json::Value &name_value  = json_value[FIELD_NAME];
  const Json::Value &field_value = json_value[FIELD_FIELD_NAME];
  const Json::Value &fields_array = json_value[FIELD_FIELDS_ARRAY];
  const Json::Value &unique_value = json_value[FIELD_UNIQUE];
  if (!name_value.isString()) {
    LOG_ERROR("Index name is not a string. json value=%s", name_value.toStyledString().c_str());
    return RC::INTERNAL;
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

  bool unique = false;
  if (unique_value.isBool()) {
    unique = unique_value.asBool();
  }

  return index.init(name_value.asCString(), field_metas, unique);
}

const char *IndexMeta::name() const { return name_.c_str(); }

const char *IndexMeta::field() const
{
  if (fields_.empty()) {
    return nullptr;
  }
  return fields_.front().c_str();
}

void IndexMeta::desc(ostream &os) const
{
  os << "index name=" << name_ << ", fields=";
  for (size_t i = 0; i < fields_.size(); i++) {
    if (i != 0) {
      os << ",";
    }
    os << fields_[i];
  }
  if (unique_) {
    os << " (unique)";
  }
}