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
// Created by WangYunlai on 2024/05/30.
//

#include "common/log/log.h"
#include "sql/operator/scalar_group_by_physical_operator.h"
#include "sql/expr/expression_tuple.h"
#include "sql/expr/composite_tuple.h"

using namespace std;
using namespace common;

ScalarGroupByPhysicalOperator::ScalarGroupByPhysicalOperator(vector<Expression *> &&expressions, unique_ptr<Expression> &&having_expression)
    : GroupByPhysicalOperator(std::move(expressions), std::move(having_expression))
{}

RC ScalarGroupByPhysicalOperator::open(Trx *trx)
{
  return open(trx, nullptr);
}

RC ScalarGroupByPhysicalOperator::open(Trx *trx, Tuple *outer_tuple)
{
  ASSERT(children_.size() == 1, "group by operator only support one child, but got %d", children_.size());

  // 保存外部 tuple
  outer_tuple_ = outer_tuple;

  // 先 open 子算子
  PhysicalOperator &child = *children_[0];
  RC                rc    = child.open(trx, outer_tuple);
  if (OB_FAIL(rc)) {
    LOG_INFO("failed to open child operator. rc=%s", strrc(rc));
    return rc;
  }

  // 基类 GroupByPhysicalOperator 中的 value_expressions_ 的作用就是构造 ExpressionTuple 来从子算子中获取需要聚合的值
  ExpressionTuple<Expression *> group_value_expression_tuple(value_expressions_);

  // 没有使用的变量，可能是历史遗留代码
  // ValueListTuple group_by_evaluated_tuple;

  // 标记是否有至少一条记录
  bool has_record = false;
  while (OB_SUCC(rc = child.next())) {
    has_record = true;
    Tuple *child_tuple = child.current_tuple();
    if (nullptr == child_tuple) {
      LOG_WARN("failed to get tuple from child operator. rc=%s", strrc(rc));
      return RC::INTERNAL;
    }

    // 如果有外部 tuple，组合成 JoinedTuple
    JoinedTuple joined_tuple;
    if (outer_tuple_) {
      joined_tuple.set_left(child_tuple);
      joined_tuple.set_right(outer_tuple_);
      child_tuple = &joined_tuple;
    }

    // 计算需要做聚合的值
    group_value_expression_tuple.set_tuple(child_tuple);

    // 第一次需要初始化 GroupValue
    if (group_value_ == nullptr) {
      AggregatorList aggregator_list;
      create_aggregator_list(aggregator_list);

      ValueListTuple child_tuple_to_value;
      rc = ValueListTuple::make(*child_tuple, child_tuple_to_value);
      if (OB_FAIL(rc)) {
        LOG_WARN("failed to make tuple to value list. rc=%s", strrc(rc));
        return rc;
      }

      // composite tuple 的第一个 tuple 保存第一次子表达式计算结果值，如果查询列中包含 group by 列，则其结果可以从中获得，如果存在未与group by列绑定的字段，那么或许可以使用这个结果值来表示其值，当然，目前的实现这种情况会直接报错;第二个 tuple 保存聚合结果
      CompositeTuple composite_tuple;
      composite_tuple.add_tuple(make_unique<ValueListTuple>(std::move(child_tuple_to_value)));
      group_value_ = make_unique<GroupValueType>(std::move(aggregator_list), std::move(composite_tuple));
    }
    
    rc = aggregate(get<0>(*group_value_), group_value_expression_tuple);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to aggregate values. rc=%s", strrc(rc));
      return rc;
    }
  }
  // 关键修复：即使没有记录，也要初始化 group_value_（用于返回默认聚合结果）
  if (!has_record) {
    // 创建空的 Aggregator 列表
    AggregatorList aggregator_list;
    create_aggregator_list(aggregator_list);

    // 创建空的 CompositeTuple
    CompositeTuple composite_tuple;
    // 第一个 tuple 为空的 ValueListTuple（因为没有原始记录）
    composite_tuple.add_tuple(make_unique<ValueListTuple>());

    group_value_ = make_unique<GroupValueType>(std::move(aggregator_list), std::move(composite_tuple));
  }

  if (RC::RECORD_EOF == rc) {
    rc = RC::SUCCESS;
  }

  if (OB_FAIL(rc)) {
    LOG_WARN("failed to get next tuple. rc=%s", strrc(rc));
    return rc;
  }

  // 得到最终聚合后的值
  if (group_value_) {
    rc = evaluate(*group_value_);
  }

  emitted_ = false;
  return rc;
}

RC ScalarGroupByPhysicalOperator::next()
{
  // 调用一次 open 后就已经完成了所有的聚合计算，调用一次 next 即标识已经将所有的结果输出完毕，所以这里直接返回终止符即可
  if (group_value_ == nullptr || emitted_) {
    return RC::RECORD_EOF;
  }

  // 应用 HAVING 过滤
  bool having_result = true;
  RC   rc            = filter(get<1>(*group_value_), having_result);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to evaluate HAVING condition. rc=%s", strrc(rc));
    return rc;
  }

  // 如果不满足 HAVING 条件，返回 EOF（因为只有一个分组）
  if (!having_result) {
    emitted_ = true;
    return RC::RECORD_EOF;
  }

  emitted_ = true;

  return RC::SUCCESS;
}

RC ScalarGroupByPhysicalOperator::close()
{
  group_value_.reset();
  emitted_ = false;
  children_[0]->close();
  return RC::SUCCESS;
}

Tuple *ScalarGroupByPhysicalOperator::current_tuple()
{
  if (group_value_ == nullptr) {
    return nullptr;
  }

  return &get<1>(*group_value_);
}