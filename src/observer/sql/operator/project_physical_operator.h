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
// Created by WangYunlai on 2022/07/01.
//

#pragma once

#include "sql/operator/physical_operator.h"
#include "sql/expr/expression_tuple.h"

/**
 * @brief 选择/投影物理算子
 * @ingroup PhysicalOperator
 */
class ProjectPhysicalOperator : public PhysicalOperator
{
public:
  ProjectPhysicalOperator(vector<unique_ptr<Expression>> &&expressions);

  virtual ~ProjectPhysicalOperator() = default;

  PhysicalOperatorType type() const override { return PhysicalOperatorType::PROJECT; }
  OpType               get_op_type() const override { return OpType::PROJECTION; }

  virtual double calculate_cost(
      LogicalProperty *prop, const vector<LogicalProperty *> &child_log_props, CostModel *cm) override
  {
    return (cm->cpu_op()) * prop->get_card();
  }

  RC open(Trx *trx) override;
  RC open(Trx *trx, Tuple *outer_tuple) override;
  RC next() override;
  RC close() override;

  int cell_num() const { return tuple_.cell_num(); }

  Tuple *current_tuple() override;

  // select 的最顶层算子是 ProjectPhysicalOperator，需要将 tuple schema 返回给 SqlResult，这里修改该函数以支持别名
  RC tuple_schema(TupleSchema &schema) const override;

  void set_ever_had_child(bool had_child) { ever_had_child_ = had_child; }
  bool ever_had_child() const { return ever_had_child_; }
  vector<unique_ptr<Expression>> &expressions() { return expressions_; }

private:
  vector<unique_ptr<Expression>>          expressions_;
  ExpressionTuple<unique_ptr<Expression>> tuple_;
  bool nexted = false; // 记录 next 函数是否被调用过
  bool ever_had_child_ = false;  // 记录是否曾经有子算子，若有则是正常的投影算子，若没有则是无表 select 场景
  unique_ptr<JoinedTuple> joined_tuple_ = nullptr; // 用于连接外部 tuple 和当前 tuple，在子查询中传递给表达式计算
};
