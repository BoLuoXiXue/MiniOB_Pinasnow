/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

//
// Created by Wangyunlai on 2022/5/22.
//

#include "sql/stmt/update_stmt.h"
#include "storage/db/db.h"
#include "storage/table/table.h"
#include "storage/table/table_meta.h"
#include "storage/field/field_meta.h"
#include "storage/common/condition_filter.h"
#include "common/log/log.h"
#include "common/sys/rc.h" // 确保包含了RC的定义

// 确保 AttrType 的字符串转换函数可用
const char *attr_type_to_string(AttrType type);

RC UpdateStmt::create(Db *db, const UpdateSqlNode &update, Stmt *&stmt)
{
  RC rc = RC::SUCCESS;
  stmt = nullptr;

  // 1. 查找并验证表是否存在
  Table *table = db->find_table(update.relation_name.c_str());
  if (nullptr == table) {
    LOG_WARN("Table not found", "table_name", update.relation_name.c_str());
    return RC::SCHEMA_TABLE_NOT_EXIST;
  }

  // 2. 查找并验证列是否存在
  const TableMeta &meta = table->table_meta();
  const FieldMeta *field = meta.field(update.attribute_name.c_str());
  if (nullptr == field) {
    LOG_WARN("Field not found in table", "field_name", update.attribute_name.c_str(), "table_name", update.relation_name.c_str());
    // 修正: 使用 rc.h 中定义的正确名称
    return RC::SCHEMA_FIELD_NOT_EXIST;
  }

  // 3. 类型检查与转换
  Value new_value = update.value;
  if (field->type() != new_value.attr_type()) {
    Value casted_value;
    casted_value.set_type(field->type());
    rc = Value::cast_to(new_value, field->type(), casted_value);
    if (RC::SUCCESS != rc) {
        LOG_WARN("Type mismatch for field", "field_name", field->name(), 
                 "expected_type", attr_type_to_string(field->type()), 
                 "actual_type", attr_type_to_string(new_value.attr_type()));
        // 修正: 使用 rc.h 中定义的正确名称
        return RC::SCHEMA_FIELD_TYPE_MISMATCH;
    }
    new_value = casted_value;
  }
  
  // 4. 解析 WHERE 条件 (已重构)
  unique_ptr<CompositeConditionFilter> filter = nullptr;
  if (!update.conditions.empty()) {
    filter = make_unique<CompositeConditionFilter>();
    // 修正: 直接调用正确的公共 init 方法，代码更简洁且正确
    rc = filter->init(*table, update.conditions.data(), update.conditions.size());
    if (RC::SUCCESS != rc) {
      LOG_WARN("Failed to init composite condition filter");
      return rc;
    }
  }

  // 5. 创建并返回UpdateStmt对象
  stmt = new (std::nothrow) UpdateStmt(table, field, new_value, std::move(filter));
  if (nullptr == stmt) {
    // 修正: 使用 rc.h 中定义的正确名称
    rc = RC::NOMEM;
    LOG_WARN("Failed to allocate memory for UpdateStmt");
  }

  return rc;
}