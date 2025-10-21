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
// Created by Wangyunlai on 2022/6/6.
//

#include "sql/stmt/select_stmt.h"
#include "common/lang/string.h"
#include "common/log/log.h"
#include "sql/stmt/filter_stmt.h"
#include "storage/db/db.h"
#include "storage/table/table.h"
#include "sql/parser/expression_binder.h"

using namespace std;
using namespace common;

// vvvvvvvvvv START OF MODIFICATION vvvvvvvvvv
// 1. 修改析构函数，移除对 filter_stmt_ 的删除
SelectStmt::~SelectStmt()
{
  // if (nullptr != filter_stmt_) {
  //   delete filter_stmt_;
  //   filter_stmt_ = nullptr;
  // }
}
// ^^^^^^^^^^ END OF MODIFICATION ^^^^^^^^^^

RC SelectStmt::create(Db *db, SelectSqlNode &select_sql, Stmt *&stmt)
{
  if (nullptr == db) {
    LOG_WARN("invalid argument. db is null");
    return RC::INVALID_ARGUMENT;
  }

  BinderContext binder_context;

  // collect tables in `from` statement
  vector<Table *>                tables;
  unordered_map<string, Table *> table_map;
  for (size_t i = 0; i < select_sql.relations.size(); i++) {
    const char *table_name = select_sql.relations[i].c_str();
    if (nullptr == table_name) {
      LOG_WARN("invalid argument. relation name is null. index=%d", i);
      return RC::INVALID_ARGUMENT;
    }

    Table *table = db->find_table(table_name);
    if (nullptr == table) {
      LOG_WARN("no such table. db=%s, table_name=%s", db->name(), table_name);
      return RC::SCHEMA_TABLE_NOT_EXIST;
    }

    binder_context.add_table(table);
    tables.push_back(table);
    table_map.insert({table_name, table});
  }

  // collect query fields in `select` statement
  vector<unique_ptr<Expression>> bound_expressions;
  ExpressionBinder expression_binder(binder_context);
  
  for (unique_ptr<Expression> &expression : select_sql.expressions) {
    RC rc = expression_binder.bind_expression(expression, bound_expressions);
    if (OB_FAIL(rc)) {
      LOG_INFO("bind expression failed. rc=%s", strrc(rc));
      return rc;
    }
  }

  vector<unique_ptr<Expression>> group_by_expressions;
  for (unique_ptr<Expression> &expression : select_sql.group_by) {
    RC rc = expression_binder.bind_expression(expression, group_by_expressions);
    if (OB_FAIL(rc)) {
      LOG_INFO("bind expression failed. rc=%s", strrc(rc));
      return rc;
    }
  }

  // vvvvvvvvvv START OF MODIFICATION vvvvvvvvvv
  // 废弃 FilterStmt::create(...)，采用与 UpdateStmt 一致的 WHERE 子句处理流程

  RC rc = RC::SUCCESS;
  unique_ptr<Expression> where_clause = nullptr;
  if (!select_sql.conditions.empty()) {
    // 1. 将 ConditionSqlNode 列表转换为未绑定的表达式树
    vector<unique_ptr<Expression>> cmp_exprs;
    for (const auto& cond_sql : select_sql.conditions) {
      unique_ptr<Expression> left(cond_sql.left_is_attr
                                  ? static_cast<Expression*>(new UnboundFieldExpr(cond_sql.left_attr.relation_name, cond_sql.left_attr.attribute_name))
                                  : static_cast<Expression*>(new ValueExpr(cond_sql.left_value)));
      unique_ptr<Expression> right(cond_sql.right_is_attr
                                   ? static_cast<Expression*>(new UnboundFieldExpr(cond_sql.right_attr.relation_name, cond_sql.right_attr.attribute_name))
                                   : static_cast<Expression*>(new ValueExpr(cond_sql.right_value)));
      cmp_exprs.emplace_back(new ComparisonExpr(cond_sql.comp, std::move(left), std::move(right)));
    }
    
    unique_ptr<Expression> unbound_expr;
    if (cmp_exprs.size() == 1) {
      unbound_expr = std::move(cmp_exprs.front());
    } else {
      unbound_expr = make_unique<ConjunctionExpr>(ConjunctionExpr::Type::AND, cmp_exprs);
    }

    // 2. 使用 ExpressionBinder 绑定表达式，这将触发类型矫正
    vector<unique_ptr<Expression>> bound_where_expressions;
    rc = expression_binder.bind_expression(unbound_expr, bound_where_expressions);
    if (RC::SUCCESS != rc) {
      LOG_WARN("Failed to bind WHERE clause expression", "rc", strrc(rc));
      return rc;
    }
    if (bound_where_expressions.size() != 1) {
      LOG_WARN("WHERE clause resolved to multiple or no expressions", "count", bound_where_expressions.size());
      return RC::INTERNAL;
    }
    where_clause = std::move(bound_where_expressions.front());
  }
  // ^^^^^^^^^^ END OF MODIFICATION ^^^^^^^^^^

  // everything alright
  SelectStmt *select_stmt = new SelectStmt();

  select_stmt->tables_.swap(tables);
  select_stmt->query_expressions_.swap(bound_expressions);
  select_stmt->where_clause_ = std::move(where_clause); // 使用新的成员变量
  select_stmt->group_by_.swap(group_by_expressions);
  stmt                      = select_stmt;
  return RC::SUCCESS;
}