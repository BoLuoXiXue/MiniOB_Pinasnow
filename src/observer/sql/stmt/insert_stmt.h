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

#pragma once

#include "common/sys/rc.h"
#include "sql/stmt/stmt.h"

class Table;
class Db;
class View;

/**
 * @brief 插入语句
 * @ingroup Statement
 */
class InsertStmt : public Stmt
{
public:
  InsertStmt() = default;
  InsertStmt(Table *table, vector<Value> &&values);

  StmtType type() const override { return StmtType::INSERT; }

public:
  static RC create(Db *db, const InsertSqlNode &insert_sql, Stmt *&stmt);

public:
  Table       *table() const { return table_; }
  const Value *values() const { return values_.data(); }
  int          value_amount() const { return static_cast<int>(values_.size()); }

private:
  /**
   * @brief 构造按表结构顺序排列的值数组，并为未指定字段填充 NULL
   * @param table 目标表
   * @param view 目标视图（如果有）
   * @param field_names 字段名列表
   * @param input_values 用户提供的值列表
   * @param ordered_values [out] 输出排序后的值数组
   * @return RC::SUCCESS 表示成功，否则返回错误码
   */
  static RC build_ordered_values(
      Table *table,
      View *view,
      const vector<string> &field_names,
      const vector<Value> &input_values,
      vector<Value> &ordered_values);

private:
  Table        *table_ = nullptr;
  vector<Value> values_;  ///< 插入的值（已按表结构顺序排列）
};
