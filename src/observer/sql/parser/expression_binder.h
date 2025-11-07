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
// Created by Wangyunlai on 2024/05/29.
//

#pragma once

#include "sql/expr/expression.h"
#include "sql/expr/expr_tokenize.h"

class BinderContext
{
public:
  BinderContext()          = default;
  virtual ~BinderContext() = default;

  void add_table(Table *table) { query_tables_.push_back(table); }
  RC add_table_alias(const string &table_name, const string &alias_name)
  {
    if(alias_name.empty()) {
      // 空别名不处理
      return RC::SUCCESS;
    }
    if(table_alias_map_.count(alias_name) > 0) {
      // 已存在该别名，说明有重复别名，报错
      return RC::SCHEMA_TABLE_ALIAS_DUPLICATE;
    }
    table_alias_map_[alias_name] = table_name;
    return RC::SUCCESS;
  }
  // 根据表名或表别名查找表，若 table_name 是表别名，则先映射为表名再查找
  Table *find_table(const char *table_name) const;

  // 新增：设置数据库指针，用于子查询绑定
  void set_db(Db *db) { db_ = db; }
  Db *get_db() const { return db_; }
  const vector<Table *> &query_tables() const { return query_tables_; }

  /**
   * @brief 设置 SELECT 列表的表达式，用于 ORDER BY 解析别名
   */
  void set_select_expressions(const vector<unique_ptr<Expression>> &expressions) {
    select_expressions_ = &expressions;
  }
  const vector<unique_ptr<Expression>>* get_select_expressions() const {
    return select_expressions_;
  }

private:
  vector<Table *> query_tables_;
  // 表别名到表名的映射，用于在绑定表达式时解析表别名
  unordered_map<string, string> table_alias_map_;
  Db *db_ = nullptr;

  // 指向 SelectStmt 中已绑定的 SELECT 列表表达式
  const vector<unique_ptr<Expression>> *select_expressions_ = nullptr;
};

/**
 * @brief 绑定表达式
 * @details 绑定表达式，就是在SQL解析后，得到文本描述的表达式，将表达式解析为具体的数据库对象
 */
class ExpressionBinder
{
public:
  ExpressionBinder(BinderContext &context) : context_(context) {}
  virtual ~ExpressionBinder() = default;

  RC bind_expression(unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &bound_expressions);

private:
  RC bind_star_expression(unique_ptr<Expression> &star_expr, vector<unique_ptr<Expression>> &bound_expressions);
  RC bind_unbound_field_expression(
      unique_ptr<Expression> &unbound_field_expr, vector<unique_ptr<Expression>> &bound_expressions);
  RC bind_field_expression(unique_ptr<Expression> &field_expr, vector<unique_ptr<Expression>> &bound_expressions);
  RC bind_value_expression(unique_ptr<Expression> &value_expr, vector<unique_ptr<Expression>> &bound_expressions);
  RC bind_cast_expression(unique_ptr<Expression> &cast_expr, vector<unique_ptr<Expression>> &bound_expressions);
  RC bind_comparison_expression(
      unique_ptr<Expression> &comparison_expr, vector<unique_ptr<Expression>> &bound_expressions);
  RC bind_conjunction_expression(
      unique_ptr<Expression> &conjunction_expr, vector<unique_ptr<Expression>> &bound_expressions);
  RC bind_arithmetic_expression(
      unique_ptr<Expression> &arithmetic_expr, vector<unique_ptr<Expression>> &bound_expressions);
  RC bind_aggregate_expression(
      unique_ptr<Expression> &aggregate_expr, vector<unique_ptr<Expression>> &bound_expressions);
  RC bind_function_expression(
      unique_ptr<Expression> &function_expr, vector<unique_ptr<Expression>> &bound_expressions);
  RC bind_match_against_expression(
      unique_ptr<Expression> &match_expr, vector<unique_ptr<Expression>> &bound_expressions);
  RC bind_tokenize_expression(
      unique_ptr<Expression> &tokenize_expr, vector<unique_ptr<Expression>> &bound_expressions);
  RC bind_subquery_expression(
      unique_ptr<Expression> &subquery_expr, vector<unique_ptr<Expression>> &bound_expressions);

private:
  BinderContext &context_;
};
