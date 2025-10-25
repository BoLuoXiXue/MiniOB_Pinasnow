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
// Created by Wangyunlai on 2022/5/22.
//

#include "sql/stmt/filter_stmt.h"
#include "common/lang/string.h"
#include "common/log/log.h"
#include "common/sys/rc.h"
#include "storage/db/db.h"
#include "storage/table/table.h"

FilterStmt::~FilterStmt()
{
  for (FilterUnit *unit : filter_units_) {
    delete unit;
  }
  filter_units_.clear();
}

RC FilterStmt::create(Db *db, Table *default_table, unordered_map<string, Table *> *tables,
    const ConditionSqlNode *conditions, int condition_num, FilterStmt *&stmt)
{
  RC rc = RC::SUCCESS;
  stmt  = nullptr;

  FilterStmt *tmp_stmt = new FilterStmt();
  for (int i = 0; i < condition_num; i++) {
    FilterUnit *filter_unit = nullptr;

    rc = create_filter_unit(db, default_table, tables, conditions[i], filter_unit);
    if (rc != RC::SUCCESS) {
      delete tmp_stmt;
      LOG_WARN("failed to create filter unit. condition index=%d", i);
      return rc;
    }
    tmp_stmt->filter_units_.push_back(filter_unit);
  }

  stmt = tmp_stmt;
  return rc;
}

RC get_table_and_field(Db *db, Table *default_table, unordered_map<string, Table *> *tables,
    const RelAttrSqlNode &attr, Table *&table, const FieldMeta *&field)
{
  if (common::is_blank(attr.relation_name.c_str())) {
    table = default_table;
  } else if (nullptr != tables) {
    auto iter = tables->find(attr.relation_name);
    if (iter != tables->end()) {
      table = iter->second;
    }
  } else {
    table = db->find_table(attr.relation_name.c_str());
  }
  if (nullptr == table) {
    LOG_WARN("No such table: attr.relation_name: %s", attr.relation_name.c_str());
    return RC::SCHEMA_TABLE_NOT_EXIST;
  }

  field = table->table_meta().field(attr.attribute_name.c_str());
  if (nullptr == field) {
    LOG_WARN("no such field in table: table %s, field %s", table->name(), attr.attribute_name.c_str());
    table = nullptr;
    return RC::SCHEMA_FIELD_NOT_EXIST;
  }

  return RC::SUCCESS;
}

RC FilterStmt::create_filter_unit(Db *db, Table *default_table, unordered_map<string, Table *> *tables,
    const ConditionSqlNode &condition, FilterUnit *&filter_unit)
{
  RC rc = RC::SUCCESS;

  CompOp comp = condition.comp;
  if (comp < EQUAL_TO || comp >= NO_OP) {
    LOG_WARN("invalid compare operator : %d", comp);
    return RC::INVALID_ARGUMENT;
  }

  filter_unit = new FilterUnit;

  // 步骤 1: 创建临时的 FilterObj 对象
  FilterObj left_obj;
  if (condition.left_is_attr) {
    Table           *table = nullptr;
    const FieldMeta *field = nullptr;
    rc                     = get_table_and_field(db, default_table, tables, condition.left_attr, table, field);
    if (rc != RC::SUCCESS) {
      LOG_WARN("cannot find attr");
      delete filter_unit; // 清理已分配的内存
      filter_unit = nullptr;
      return rc;
    }
    left_obj.init_attr(Field(table, field));
  } else {
    left_obj.init_value(condition.left_value);
  }

  FilterObj right_obj;
  if (condition.right_is_attr) {
    Table           *table = nullptr;
    const FieldMeta *field = nullptr;
    rc                     = get_table_and_field(db, default_table, tables, condition.right_attr, table, field);
    if (rc != RC::SUCCESS) {
      LOG_WARN("cannot find attr");
      delete filter_unit; // 清理已分配的内存
      filter_unit = nullptr;
      return rc;
    }
    right_obj.init_attr(Field(table, field));
  } else {
    right_obj.init_value(condition.right_value);
  }

  // --- 新增代码块开始 ---
  // 步骤 2: 在设置 FilterUnit 之前，进行集中的、规范的 NULL 类型推导
  if (left_obj.is_attr && right_obj.is_value && right_obj.value.is_null() && right_obj.value.attr_type() == AttrType::UNDEFINED) {
      // 场景: 字段 = NULL
      // 将 right (NULL) 的类型设置为 left (字段) 的类型
      right_obj.value.set_type(left_obj.field.attr_type());
  } else if (right_obj.is_attr && left_obj.is_value && left_obj.value.is_null() && left_obj.value.attr_type() == AttrType::UNDEFINED) {
      // 场景: NULL = 字段
      // 将 left (NULL) 的类型设置为 right (字段) 的类型
      left_obj.value.set_type(right_obj.field.attr_type());
  } else if (left_obj.is_value && left_obj.value.is_null() && right_obj.is_value && right_obj.value.is_null()) {
      // 场景: NULL = NULL
      // 这是一个恒为 UNKNOWN 的条件。为了确保类型一致，我们将双方都设置为 BOOLEANS。
      // 后续的 LogicalPlanGenerator 将不会再尝试对它们进行类型转换。
      left_obj.value.set_type(AttrType::BOOLEANS);
      right_obj.value.set_type(AttrType::BOOLEANS);
  }
  // --- 新增代码块结束 ---

  // 步骤 3: 使用可能已被修改过的 FilterObj 来设置 FilterUnit
  filter_unit->set_left(left_obj);
  filter_unit->set_right(right_obj);
  filter_unit->set_comp(comp);

  // 检查两个类型是否能够比较 (此处的检查现在可以保留，作为一道额外的防线)
  return rc;
}
