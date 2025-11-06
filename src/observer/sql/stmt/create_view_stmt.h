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

#pragma once

#include "common/lang/string.h"
#include "sql/stmt/stmt.h"
#include "sql/parser/parse_defs.h"

class Db;

/**
 * @brief 表示创建视图的语句
 * @ingroup Statement
 */
class CreateViewStmt : public Stmt
{
public:
  CreateViewStmt(const string &view_name, const vector<string> &column_names, SelectSqlNode *select_sql)
      : view_name_(view_name), column_names_(column_names), select_sql_(select_sql)
  {}
  virtual ~CreateViewStmt() = default;

  StmtType type() const override { return StmtType::CREATE_VIEW; }

  const string        &view_name() const { return view_name_; }
  const vector<string> &column_names() const { return column_names_; }
  SelectSqlNode       *select_sql() const { return select_sql_; }

  static RC create(Db *db, const CreateViewSqlNode &create_view, Stmt *&stmt);

private:
  string        view_name_;
  vector<string> column_names_;  ///< 视图列名列表（可选）
  SelectSqlNode *select_sql_;  // 指针,不拥有，
};
