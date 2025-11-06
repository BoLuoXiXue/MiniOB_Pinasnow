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

#include "sql/operator/view_scan_physical_operator.h"
#include "storage/view/view.h"
#include "sql/operator/physical_operator.h"
#include "sql/expr/expression.h"
#include "common/log/log.h"

RC ViewScanPhysicalOperator::open(Trx *trx)
{
  return open(trx, nullptr);
}

RC ViewScanPhysicalOperator::open(Trx *trx, Tuple *outer_tuple)
{
  // 保存外部 tuple
  outer_tuple_ = outer_tuple;

  if (view_ == nullptr) {
    LOG_WARN("View is null in ViewScanPhysicalOperator");
    return RC::INTERNAL;
  }

  PhysicalOperator *physical_oper = view_->physical_operator();
  if (physical_oper == nullptr) {
    LOG_WARN("View physical operator is null: %s", view_->name().c_str());
    return RC::INTERNAL;
  }

  // 打开视图的物理算子
  RC rc = physical_oper->open(trx, outer_tuple);
  if (OB_FAIL(rc)) {
    LOG_WARN("Failed to open view physical operator: %s, rc=%s", view_->name().c_str(), strrc(rc));
    return rc;
  }

  return RC::SUCCESS;
}

RC ViewScanPhysicalOperator::next()
{
  RC rc = RC::SUCCESS;
  PhysicalOperator *physical_oper = view_->physical_operator();
  if (physical_oper == nullptr) {
    LOG_WARN("View physical operator is null: %s", view_->name().c_str());
    return RC::INTERNAL;
  }

  // 如果没有谓词，直接返回下一条记录
  if (predicates_.empty()) {
    return physical_oper->next();
  }

  // 有谓词时，需要过滤
  bool filter_result = false;
  while (OB_SUCC(rc = physical_oper->next())) {
    Tuple *tuple = physical_oper->current_tuple();
    rc = filter(tuple, filter_result);
    if (rc != RC::SUCCESS) {
      LOG_TRACE("record filtered failed=%s", strrc(rc));
      return rc;
    }

    if (filter_result) {
      break;
    }
  }
  return rc;
}

RC ViewScanPhysicalOperator::close()
{
  PhysicalOperator *physical_oper = view_->physical_operator();
  if (physical_oper == nullptr) {
    LOG_WARN("View physical operator is null: %s", view_->name().c_str());
    return RC::INTERNAL;
  }

  // 关闭视图的物理算子
  return physical_oper->close();
}

Tuple *ViewScanPhysicalOperator::current_tuple()
{
  PhysicalOperator *physical_oper = view_->physical_operator();

  // 返回视图物理算子的当前元组
  return physical_oper->current_tuple();
}

RC ViewScanPhysicalOperator::tuple_schema(TupleSchema &schema) const
{
  if (view_ == nullptr) {
    return RC::INTERNAL;
  }

  PhysicalOperator *physical_oper = view_->physical_operator();
  if (physical_oper == nullptr) {
    LOG_WARN("View physical operator is null: %s", view_->name().c_str());
    return RC::INTERNAL;
  }

  // 返回视图物理算子的 tuple schema
  return physical_oper->tuple_schema(schema);
}

void ViewScanPhysicalOperator::set_predicates(vector<unique_ptr<Expression>> &&exprs)
{
  predicates_ = std::move(exprs);
}

RC ViewScanPhysicalOperator::filter(Tuple *tuple, bool &result)
{
  RC    rc = RC::SUCCESS;
  Value value;
  
  // 如果有外部 tuple，组合成 JoinedTuple 传给表达式
  Tuple *eval_tuple = tuple;
  JoinedTuple joined_tuple;
  if (outer_tuple_) {
    joined_tuple.set_left(tuple);
    joined_tuple.set_right(outer_tuple_);
    eval_tuple = &joined_tuple;
  }

  for (unique_ptr<Expression> &expr : predicates_) {
    rc = expr->get_value(*eval_tuple, value);
    if (rc != RC::SUCCESS) {
      return rc;
    }

    bool tmp_result = value.get_boolean();
    if (!tmp_result) {
      result = false;
      return rc;
    }
  }

  result = true;
  return rc;
}
