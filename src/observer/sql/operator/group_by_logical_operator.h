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
// Created by WangYunlai on 2024/05/29.
//

#pragma once

#include "sql/operator/logical_operator.h"

class GroupByLogicalOperator : public LogicalOperator
{
public:
  GroupByLogicalOperator(vector<unique_ptr<Expression>> &&group_by_exprs, vector<Expression *> &&expressions,
  unique_ptr<Expression> &&having_exprs = {});  // 新增：HAVING 表达式

  virtual ~GroupByLogicalOperator() = default;

  LogicalOperatorType type() const override { return LogicalOperatorType::GROUP_BY; }
  OpType              get_op_type() const override { return OpType::LOGICALGROUPBY; }

  auto &group_by_expressions() { return group_by_expressions_; }
  auto &aggregate_expressions() { return aggregate_expressions_; }
  auto &having_expression() { return having_expression_; }  // 新增：获取 HAVING 表达式

private:
  vector<unique_ptr<Expression>> group_by_expressions_;
  vector<Expression *>           aggregate_expressions_;  ///< 输出的表达式，可能包含聚合函数
  unique_ptr<Expression>         having_expression_;      ///< 新增：HAVING 过滤条件，使用一个联结表达式表示
};
