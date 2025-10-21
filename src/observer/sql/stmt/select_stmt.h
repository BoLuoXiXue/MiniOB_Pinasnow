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
  static RC create(Db *db, SelectSqlNode &select_sql, Stmt *&stmt);

public:
  const vector<Table *> &tables() const { return tables_; }
  
  // vvvvvvvvvv START OF MODIFICATION vvvvvvvvvv
  // 1. 删除旧的 filter_stmt() 接口
  // FilterStmt            *filter_stmt() const { return filter_stmt_; }

  // 2. 添加与 UpdateStmt 一致的新接口
  Expression *where_clause() const { return where_clause_.get(); }
  unique_ptr<Expression> release_where_clause() { return std::move(where_clause_); }
  // ^^^^^^^^^^ END OF MODIFICATION ^^^^^^^^^^

  vector<unique_ptr<Expression>> &query_expressions() { return query_expressions_; }
  vector<unique_ptr<Expression>> &group_by() { return group_by_; }

private:
  vector<unique_ptr<Expression>> query_expressions_;
  vector<Table *>                tables_;
  
  // vvvvvvvvvv START OF MODIFICATION vvvvvvvvvv
  // 3. 将 filter_stmt_ 成员替换为 where_clause_
  // FilterStmt                    *filter_stmt_ = nullptr;
  unique_ptr<Expression>         where_clause_ = nullptr;
  // ^^^^^^^^^^ END OF MODIFICATION ^^^^^^^^^^
  
  vector<unique_ptr<Expression>> group_by_;
};