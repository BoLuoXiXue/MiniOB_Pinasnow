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

#include "sql/operator/physical_operator.h"
#include "common/sys/rc.h"

class View;

/**
 * @brief 视图扫描物理算子
 * @ingroup PhysicalOperator
 * @details 从视图中获取数据，实际上是执行视图对应的物理算子
 */
class ViewScanPhysicalOperator : public PhysicalOperator
{
public:
  ViewScanPhysicalOperator(View *view) : view_(view) {}
  virtual ~ViewScanPhysicalOperator() = default;

  PhysicalOperatorType type() const override { return PhysicalOperatorType::VIEW_SCAN; }

  RC open(Trx *trx) override;
  RC open(Trx *trx, Tuple *outer_tuple) override;
  RC next() override;
  RC close() override;

  Tuple *current_tuple() override;

  RC tuple_schema(TupleSchema &schema) const override;

  void set_predicates(vector<unique_ptr<Expression>> &&exprs);
  void set_view_alias(const string &view_alias) { view_alias_ = view_alias; }

private:
  RC filter(Tuple *tuple, bool &result);

private:
  View *view_ = nullptr;  ///< 要扫描的视图
  vector<unique_ptr<Expression>> predicates_;  ///< 谓词表达式
  Tuple *outer_tuple_ = nullptr;  ///< 外部 tuple，用于子查询场景
  string view_alias_;  ///< 视图别名（如果使用了别名）
};
