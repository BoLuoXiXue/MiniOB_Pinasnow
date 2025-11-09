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
// Created by Wangyunlai on 2022/6/5.
//

#pragma once

#include "common/sys/rc.h"
#include "sql/stmt/stmt.h"
#include "storage/field/field.h"

class FieldMeta;
class FilterStmt;
class Db;
class Table;
class View;
class BinderContext;

/**
 * @brief 表示select语句
 * @ingroup Statement
 */
class SelectStmt : public Stmt
{
public:
  SelectStmt() = default;
  ~SelectStmt() override;

  StmtType type() const override { return StmtType::SELECT; }

public:
  static RC create(Db *db, SelectSqlNode &select_sql, Stmt *&stmt, BinderContext *outer_context = nullptr);

public:
  vector<Table *> &tables() { return tables_; }
  const vector<string> &table_aliases() const { return table_aliases_; }
  vector<View *>  &views() { return views_; }
  const vector<string> &view_aliases() const { return view_aliases_; }

  // 1. 移除新接口
  // Expression *where_clause() const { return where_clause_.get(); }
  // unique_ptr<Expression> release_where_clause() { return std::move(where_clause_); }
 
  // 2. 恢复旧接口
  FilterStmt *filter_stmt() const { return filter_stmt_; }

  vector<unique_ptr<Expression>> &query_expressions() { return query_expressions_; }
  const vector<unique_ptr<Expression>> &query_expressions() const { return query_expressions_; }
  vector<unique_ptr<Expression>> &group_by() { return group_by_; }
  // 新增：获取 HAVING 子句的 FilterStmt
  FilterStmt *having_filter_stmt() { return having_filter_stmt_; }
  // 新增：获取 ORDER BY 子句
  vector<OrderByNode> &order_by() { return order_by_; }
  int limit_count() const { return limit_count_; }

private:
  vector<unique_ptr<Expression>> query_expressions_;
  vector<Table *>                tables_;
  vector<string>                 table_aliases_;    ///< 与 tables_ 一一对应，存储表别名
  vector<View *>                 views_;   ///< FROM 子句中的视图列表
  vector<string>                 view_aliases_;    ///< 与 views_ 一一对应，存储视图别名
  
  FilterStmt *filter_stmt_ = nullptr;
  
  vector<unique_ptr<Expression>> group_by_;

  // 新增：存储 HAVING 子句的过滤条件
  FilterStmt *having_filter_stmt_ = nullptr;

  // 新增：存储 ORDER BY 子句
  vector<OrderByNode> order_by_;

  int limit_count_ = -1;  ///< LIMIT 值，-1 表示未指定
};