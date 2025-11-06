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

#include "sql/stmt/delete_stmt.h"
#include "common/log/log.h"
#include "sql/stmt/filter_stmt.h"
#include "storage/db/db.h"
#include "storage/table/table.h"
#include "storage/view/view.h"

DeleteStmt::DeleteStmt(Table *table, FilterStmt *filter_stmt, View *view) 
    : table_(table), filter_stmt_(filter_stmt), view_(view) {}

DeleteStmt::~DeleteStmt()
{
  if (nullptr != filter_stmt_) {
    delete filter_stmt_;
    filter_stmt_ = nullptr;
  }
}

RC DeleteStmt::create(Db *db, DeleteSqlNode &delete_sql, Stmt *&stmt)
{
  const char *table_name = delete_sql.relation_name.c_str();
  if (nullptr == db || nullptr == table_name) {
    LOG_WARN("invalid argument. db=%p, table_name=%p", db, table_name);
    return RC::INVALID_ARGUMENT;
  }

  // check whether the table exists
  Table *table = db->find_table(table_name);
  View *view = nullptr;
  
  // 如果不是表，尝试查找视图
  if (nullptr == table) {
    view = db->find_view(table_name);
    if (view != nullptr) {
      // 检查视图是否可删除
      RC rc = view->check_deletable();
      if (rc != RC::SUCCESS) {
        LOG_WARN("View is not deletable. view=%s", table_name);
        return rc;
      }
      
      // 使用视图的基础表
      // 不考虑嵌套视图更新，直接使用第一个基础表
      const auto &base_tables = view->base_tables();
      if (base_tables.empty()) {
        LOG_WARN("view has no base tables. view=%s", table_name);
        return RC::INTERNAL;
      }
      table = base_tables[0];
      LOG_INFO("Deleting from view %s, using base table %s", table_name, table->name());
    }
  }
  
  if (nullptr == table) {
    LOG_WARN("no such table or view. db=%s, name=%s", db->name(), table_name);
    return RC::SCHEMA_TABLE_NOT_EXIST;
  }

  vector<pair<RelationWithAlias, Table *>> table_alias_vec;
  // 无论是表还是视图,都使用原始的 table_name(可能是视图名)，名称在 FilterStmt 中查找，如果是视图，FilterStmt 会根据名称找到视图
  table_alias_vec.emplace_back(make_pair(RelationWithAlias{string(table_name), ""}, table));

  FilterStmt *filter_stmt = nullptr;
  RC          rc          = FilterStmt::create(
      db, table, &table_alias_vec, delete_sql.conditions.data(), static_cast<int>(delete_sql.conditions.size()), filter_stmt);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to create filter statement. rc=%d:%s", rc, strrc(rc));
    return rc;
  }

  stmt = new DeleteStmt(table, filter_stmt, view);
  return rc;
}
