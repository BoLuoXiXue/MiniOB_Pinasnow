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

#include "sql/operator/logical_operator.h"
#include "storage/field/field.h"

class View;

/**
 * @brief 视图获取逻辑算子
 * @ingroup LogicalOperator
 */
class ViewGetLogicalOperator : public LogicalOperator
{
public:
  ViewGetLogicalOperator(View *view): view_(view) {}
  ViewGetLogicalOperator(View *view, const string &view_alias): view_(view), view_alias_(view_alias) {}
  virtual ~ViewGetLogicalOperator() = default;

  LogicalOperatorType type() const override { return LogicalOperatorType::VIEW_GET; }

  View *view() const { return view_; }
  const string &view_alias() const { return view_alias_; }

  void set_predicates(vector<unique_ptr<Expression>> &&exprs);
  auto predicates() -> vector<unique_ptr<Expression>> & { return predicates_; }

private:
  View *view_ = nullptr;
  
  // 与当前视图相关的过滤操作，可以尝试在遍历数据时执行
  vector<unique_ptr<Expression>> predicates_;
  string view_alias_;  ///< 视图别名（如果使用了别名）
};
