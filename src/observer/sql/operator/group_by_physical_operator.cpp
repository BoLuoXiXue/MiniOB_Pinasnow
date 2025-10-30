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
// Created by WangYunlai on 2024/06/11.
//

#include "common/log/log.h"
#include "common/lang/ranges.h"
#include "sql/operator/group_by_physical_operator.h"
#include "sql/expr/expression_tuple.h"
#include "sql/expr/composite_tuple.h"

using namespace std;
using namespace common;

GroupByPhysicalOperator::GroupByPhysicalOperator(vector<Expression *> &&expressions, unique_ptr<Expression> &&having_expression)
{
  aggregate_expressions_ = std::move(expressions);
  having_expression_    = std::move(having_expression);
  value_expressions_.reserve(aggregate_expressions_.size());
  ranges::for_each(aggregate_expressions_, [this](Expression *expr) {
    // 从聚合表达式中提取子表达式，存储到value_expressions_中，用于后续计算聚合值时使用
    auto       *aggregate_expr = static_cast<AggregateExpr *>(expr);
    Expression *child_expr     = aggregate_expr->child().get();
    ASSERT(child_expr != nullptr, "aggregate expression must have a child expression");
    value_expressions_.emplace_back(child_expr);
  });
}

void GroupByPhysicalOperator::create_aggregator_list(AggregatorList &aggregator_list)
{
  aggregator_list.clear();
  aggregator_list.reserve(aggregate_expressions_.size());
  std::ranges::for_each(aggregate_expressions_, [&aggregator_list](Expression *expr) {
    // 为每个聚合表达式创建对应的累加器：
    auto *aggregate_expr = static_cast<AggregateExpr *>(expr);
    // 从聚合表达式中创建累加器
    aggregator_list.emplace_back(aggregate_expr->create_aggregator());
  });
}

RC GroupByPhysicalOperator::aggregate(AggregatorList &aggregator_list, const Tuple &tuple)
{
  // Tuple 中只包含聚合列
  ASSERT(static_cast<int>(aggregator_list.size()) == tuple.cell_num(), 
         "aggregator list size must be equal to tuple size. aggregator num: %d, tuple num: %d",
         aggregator_list.size(), tuple.cell_num());

  RC        rc = RC::SUCCESS;
  Value     value;
  const int size = static_cast<int>(aggregator_list.size());
  for (int i = 0; i < size; i++) {
    Aggregator *aggregator = aggregator_list[i].get();

    // 注意后续可能要区分系统字段和用户字段
    // tuple 中的字段顺序和 aggregator_list 中的累加器顺序是一一对应的
    rc = tuple.cell_at(i, value);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to get value from expression. rc=%s", strrc(rc));
      return rc;
    }

    rc = aggregator->accumulate(value);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to accumulate value. rc=%s", strrc(rc));
      return rc;
    }
  }

  return rc;
}

RC GroupByPhysicalOperator::evaluate(GroupValueType &group_value)
{
  RC rc = RC::SUCCESS;

  vector<TupleCellSpec> aggregator_names;
  // 从聚合表达式中提取信息
  for (Expression *expr : aggregate_expressions_) {
    aggregator_names.emplace_back(expr->name());
  }

  AggregatorList &aggregators           = get<0>(group_value);
  CompositeTuple &composite_value_tuple = get<1>(group_value);

  ValueListTuple evaluated_tuple;
  vector<Value>  values;
  // 计算每个聚合器的最终值，聚合器从传入的 GroupValueType 中获取
  for (unique_ptr<Aggregator> &aggregator : aggregators) {
    Value value;
    rc = aggregator->evaluate(value);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to evaluate aggregator. rc=%s", strrc(rc));
      return rc;
    }
    values.emplace_back(value);
  }

  evaluated_tuple.set_cells(values);
  evaluated_tuple.set_names(aggregator_names);

  // 从 Aggregator 中单独的值，到 valuelisttuple，再到 compositetuple
  composite_value_tuple.add_tuple(make_unique<ValueListTuple>(std::move(evaluated_tuple)));

  return rc;
}

RC GroupByPhysicalOperator::filter(const Tuple &tuple, bool &result)
{
  result = true;  // 默认为 true，表示通过过滤

  // 如果没有 HAVING 条件，直接返回 true
  if (having_expression_ == nullptr) {
    return RC::SUCCESS;
  }

  // 计算 HAVING 表达式的值
  Value value;
  RC    rc = having_expression_->get_value(tuple, value);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to evaluate HAVING expression. rc=%s", strrc(rc));
    return rc;
  }

  // HAVING 表达式必须返回布尔值
  if (value.attr_type() != AttrType::BOOLEANS) {
    LOG_WARN("HAVING expression must return a boolean value");
    return RC::INVALID_ARGUMENT;
  }

  result = value.get_boolean();
  return RC::SUCCESS;
}