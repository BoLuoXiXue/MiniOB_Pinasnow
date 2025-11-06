/* Copyright (c) 2021OceanBase and/or its affiliates. All rights reserved.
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

#include "sql/stmt/insert_stmt.h"
#include "sql/stmt/select_stmt.h"
#include "sql/expr/expression.h"
#include "common/log/log.h"
#include "storage/db/db.h"
#include "storage/table/table.h"
#include "storage/view/view.h"
#include <unordered_map>

InsertStmt::InsertStmt(Table *table, vector<Value> &&values)
    : table_(table), values_(std::move(values))
{}

RC InsertStmt::create(Db *db, const InsertSqlNode &inserts, Stmt *&stmt)
{
  const char *table_name = inserts.relation_name.c_str();
  if (nullptr == db || nullptr == table_name || inserts.values.empty()) {
    LOG_WARN("invalid argument. db=%p, table_name=%p, value_num=%d",
        db, table_name, static_cast<int>(inserts.values.size()));
    return RC::INVALID_ARGUMENT;
  }

  // check whether the table or view exists
  Table *table = db->find_table(table_name);
  View *view = nullptr;
  
  // 如果不是表，尝试查找视图
  if (nullptr == table) {
    view = db->find_view(table_name);
    if (nullptr == view) {
      LOG_WARN("no such table or view. db=%s, table_name=%s", db->name(), table_name);
      return RC::SCHEMA_TABLE_NOT_EXIST;
    }
    LOG_INFO("Found view %s for insert operation", table_name);
  }

  // 获取字段列表（如果未指定，默认为所有用户字段）
  vector<string> field_names;
  if (inserts.field_names.empty()) {
    // 未指定字段列表，默认为表或视图的所有列
    if (view != nullptr) {
      field_names = view->column_names();
    } else {
      // 获取表的所有用户字段
      const TableMeta &table_meta = table->table_meta();
      for (int i = 0; i < table_meta.field_num(); i++) {
        const FieldMeta *field_meta = table_meta.field(i);
        if (field_meta->visible()) {
          field_names.push_back(field_meta->name());
        }
      }
    }
  } else {
    field_names = inserts.field_names;
  }
  
  // 检查字段数量与值数量是否匹配
  if (field_names.size() != inserts.values.size()) {
    LOG_WARN("field count mismatch. field_num=%d, value_num=%d", 
             static_cast<int>(field_names.size()), static_cast<int>(inserts.values.size()));
    return RC::SCHEMA_FIELD_MISSING;
  }
  
  // 验证字段列表，并获取目标表
  RC rc;
  if (view != nullptr) {
    Table *target_table = nullptr;
    rc = view->check_insertable(field_names, target_table);
    if (rc != RC::SUCCESS) {
      return rc;
    }
    // 使用 check_insertable 返回的目标表
    table = target_table;
    LOG_INFO("Inserting into view %s, target table is %s", table_name, table->name());
  } else {
    rc = table->check_insert_fields(field_names);
    if (rc != RC::SUCCESS) {
      return rc;
    }
  }
  
  // 构造按表结构顺序排列的值数组
  vector<Value> ordered_values;
  rc = build_ordered_values(table, view, field_names, inserts.values, ordered_values);
  if (rc != RC::SUCCESS) {
    return rc;
  }
  
  stmt = new InsertStmt(table, std::move(ordered_values));
  return RC::SUCCESS;
}

RC InsertStmt::build_ordered_values(
    Table *table,
    View *view,
    const vector<string> &field_names,
    const vector<Value> &input_values,
    vector<Value> &ordered_values)
{
  const TableMeta &table_meta = table->table_meta();
  const int user_field_num = table_meta.field_num() - table_meta.sys_field_num();
  
  // 创建insert字段名到值索引的映射
  unordered_map<string, int> field_value_map;
  for (size_t i = 0; i < field_names.size(); i++) {
    field_value_map[field_names[i]] = i;
  }
  
  ordered_values.clear();
  ordered_values.reserve(user_field_num);
  
  if (view != nullptr) {
    // 视图插入：使用视图的字段映射，按照表字段顺序构造 values
    const auto &field_mappings = view->field_mappings();
    
    // 遍历表的字段，按表字段顺序查找对应的视图字段值
    for (int i = 0; i < table_meta.field_num(); i++) {
      const FieldMeta *field_meta = table_meta.field(i);
      if (!field_meta->visible()) {
        continue;
      }
      
      bool found = false;
      // 查找视图中是否有对应的字段映射到此表字段
      for (size_t j = 0; j < view->column_names().size(); j++) {
        const string &view_col_name = view->column_names()[j];
        
        // 检查用户是否指定了这个视图列
        auto it = field_value_map.find(view_col_name);
        if (it == field_value_map.end()) {
          continue;
        }
        
        // 使用视图的字段映射检查是否映射到当前表字段
        if (j < field_mappings.size()) {
          const auto &mapping = field_mappings[j];
          if (mapping.first == table && mapping.second == field_meta) {
            // 找到匹配的映射
            ordered_values.push_back(input_values[it->second]);
            found = true;
            break;
          }
        }
      }
      
      if (!found) {
        // 未指定的字段填充 NULL（已在 check_insert_fields 中验证过可为 NULL）
        Value null_value;
        null_value.set_null();
        ordered_values.push_back(null_value);
      }
    }
  } else {
    // 表插入：直接按表结构顺序排列
    for (int i = 0; i < table_meta.field_num(); i++) {
      const FieldMeta *field_meta = table_meta.field(i);
      if (!field_meta->visible()) {
        continue;
      }
      
      auto it = field_value_map.find(field_meta->name());
      if (it != field_value_map.end()) {
        ordered_values.push_back(input_values[it->second]);
      } else {
        // 未指定的字段填充 NULL（已在 check_insert_fields 中验证过可为 NULL）
        Value null_value;
        null_value.set_null();
        ordered_values.push_back(null_value);
      }
    }
  }
  
  return RC::SUCCESS;
}
