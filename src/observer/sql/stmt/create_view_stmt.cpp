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
// Created for view support
//

#include "sql/stmt/create_view_stmt.h"
#include "storage/db/db.h"
#include "common/log/log.h"

RC CreateViewStmt::create(Db *db, const CreateViewSqlNode &create_view, Stmt *&stmt)
{
  // 验证视图名称
  if (create_view.view_name.empty()) {
    LOG_WARN("View name cannot be empty");
    return RC::INVALID_ARGUMENT;
  }

  // 验证 SELECT 语句
  if (!create_view.select_sql || create_view.select_sql->flag != SCF_SELECT) {
    LOG_WARN("Invalid SELECT statement in CREATE VIEW");
    return RC::INVALID_ARGUMENT;
  }

  // 检查视图是否已存在
  if (db->find_view(create_view.view_name.c_str()) != nullptr) {
    LOG_WARN("View already exists: %s", create_view.view_name.c_str());
    return RC::SCHEMA_TABLE_EXIST;
  }

  // 如果提供了列名，验证列名数量与 SELECT 语句中的表达式数量是否匹配
  const SelectSqlNode &select_sql = create_view.select_sql->selection;
  if (!create_view.column_names.empty()) {
    if (create_view.column_names.size() != select_sql.expressions.size()) {
      LOG_WARN("Column count mismatch: view has %zu columns but SELECT has %zu expressions",
               create_view.column_names.size(), select_sql.expressions.size());
      return RC::INVALID_ARGUMENT;
    }
  }

  // 创建 CreateViewStmt
  stmt = new CreateViewStmt(create_view.view_name, create_view.column_names, &(create_view.select_sql->selection));
  LOG_INFO("Successfully created CreateViewStmt for view: %s", create_view.view_name.c_str());
  return RC::SUCCESS;
}
