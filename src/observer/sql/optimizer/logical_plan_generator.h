/* Copyright (c) 2023 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

//
// Created by Wangyunlai on 2023/08/16.
//

#pragma once

#include "common/lang/memory.h"
#include "common/sys/rc.h"
#include "common/type/attr_type.h"

class Stmt;
class CalcStmt;
class SelectStmt;
class FilterStmt;
class InsertStmt;
class DeleteStmt;
class UpdateStmt;
class UnionStmt;
class ExplainStmt;
class LogicalOperator;
class ViewGetLogicalOperator;
class ConjunctionExpr; // 用于创建过滤条件表达式

class LogicalPlanGenerator
{
public:
  LogicalPlanGenerator()          = default;
  virtual ~LogicalPlanGenerator() = default;

  RC create(Stmt *stmt, unique_ptr<LogicalOperator> &logical_operator);

private:
  RC create_plan(CalcStmt *calc_stmt, unique_ptr<LogicalOperator> &logical_operator);
  RC create_plan(SelectStmt *select_stmt, unique_ptr<LogicalOperator> &logical_operator);
  RC create_plan(FilterStmt *filter_stmt, unique_ptr<LogicalOperator> &logical_operator);
  RC create_plan(InsertStmt *insert_stmt, unique_ptr<LogicalOperator> &logical_operator);
  RC create_plan(DeleteStmt *delete_stmt, unique_ptr<LogicalOperator> &logical_operator);
  RC create_plan(UpdateStmt *update_stmt, unique_ptr<LogicalOperator> &logical_operator);
  RC create_plan(UnionStmt *union_stmt, unique_ptr<LogicalOperator> &logical_operator);
  RC create_plan(ExplainStmt *explain_stmt, unique_ptr<LogicalOperator> &logical_operator);

  RC create_group_by_plan(SelectStmt *select_stmt, unique_ptr<LogicalOperator> &logical_operator);

  int implicit_cast_cost(AttrType from, AttrType to);
  // 创建过滤条件表达式，统一 where 和 having 的处理
  RC create_conjunction_expr(
      FilterStmt *filter_stmt, unique_ptr<ConjunctionExpr> &conjunction_expr);
  // 新增：创建 ORDER BY 逻辑算子
  RC create_order_by_plan(SelectStmt *select_stmt, unique_ptr<LogicalOperator> &logical_operator);
  RC create_limit_plan(SelectStmt *select_stmt, unique_ptr<LogicalOperator> &logical_operator);
  // 为 FilterStmt 中的所有子查询创建逻辑算子
  RC create_subquery_operators_for_filter(FilterStmt *filter_stmt);
  // 为 UpdateStmt 中的所有子查询创建逻辑算子
  RC create_subquery_operators_for_update(UpdateStmt *update_stmt);
};
