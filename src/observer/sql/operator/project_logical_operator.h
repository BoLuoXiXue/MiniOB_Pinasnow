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
// Created by WangYunlai on 2022/12/08.
//

#pragma once

#include "sql/expr/expression.h"
#include "sql/operator/logical_operator.h"
#include "storage/field/field.h"

/**
 * @brief project 表示投影运算
 * @ingroup LogicalOperator
 * @details 从表中获取数据后，可能需要过滤，投影，连接等等。
 */
class ProjectLogicalOperator : public LogicalOperator
{
public:
  ProjectLogicalOperator(vector<unique_ptr<Expression>> &&expressions);
  virtual ~ProjectLogicalOperator() = default;

  LogicalOperatorType         type() const override { return LogicalOperatorType::PROJECTION; }
  OpType                      get_op_type() const override { return OpType::LOGICALPROJECTION; }
  unique_ptr<LogicalProperty> find_log_prop(const vector<LogicalProperty *> &log_props) override;
  void                        set_ever_had_child(bool had_child) { ever_had_child_ = had_child; }
  bool                        ever_had_child() const { return ever_had_child_; }

  vector<unique_ptr<Expression>>       &expressions() { return expressions_; }
  const vector<unique_ptr<Expression>> &expressions() const { return expressions_; }
private:
  bool ever_had_child_ = false;  // 记录是否曾经有子算子，若有则是正常的投影算子，若没有则是无表 select 场景
};
