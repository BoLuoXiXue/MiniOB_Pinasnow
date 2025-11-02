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
#include "sql/operator/hash_group_by_physical_operator.h"
#include "sql/expr/expression_tuple.h"
#include "sql/expr/composite_tuple.h"

using namespace std;
using namespace common;

HashGroupByPhysicalOperator::HashGroupByPhysicalOperator(
    vector<unique_ptr<Expression>> &&group_by_exprs, vector<Expression *> &&expressions, unique_ptr<Expression> &&having_expression)
    : GroupByPhysicalOperator(std::move(expressions), std::move(having_expression)), group_by_exprs_(std::move(group_by_exprs))
{
}

RC HashGroupByPhysicalOperator::open(Trx *trx)
{
  ASSERT(children_.size() == 1, "group by operator only support one child, but got %d", children_.size());

  // 首先打开子算子
  PhysicalOperator &child = *children_[0];
  RC                rc    = child.open(trx);
  if (OB_FAIL(rc)) {
    LOG_INFO("failed to open child operator. rc=%s", strrc(rc));
    return rc;
  }

  // 用于计算聚合值的表达式元组
  ExpressionTuple<Expression *> group_value_expression_tuple(value_expressions_);

  // 未使用变量，可能是遗留代码
  // ValueListTuple group_by_evaluated_tuple;

  while (OB_SUCC(rc = child.next())) {
    Tuple *child_tuple = child.current_tuple();
    if (nullptr == child_tuple) {
      LOG_WARN("failed to get tuple from child operator. rc=%s", strrc(rc));
      return RC::INTERNAL;
    }

    // 找到对应的group
    GroupType *found_group = nullptr;
    rc                     = find_group(*child_tuple, found_group);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to find group. rc=%s", strrc(rc));
      return rc;
    }

    // 计算需要做聚合的值
    group_value_expression_tuple.set_tuple(child_tuple);

    // 计算聚合值
    GroupValueType &group_value = get<1>(*found_group);
    rc = aggregate(get<0>(group_value), group_value_expression_tuple);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to aggregate values. rc=%s", strrc(rc));
      return rc;
    }
  }

  // 对于有 GROUP BY 子句的查询，如果没有记录，不应该返回任何结果，GROUP BY 查询在空表上返回空结果集
  // 与 ScalarGroupBy 不同，HashGroupBy 有明确的分组条件，空表意味着没有任何分组
  if (RC::RECORD_EOF == rc) {
    rc = RC::SUCCESS;
  }

  if (OB_FAIL(rc)) {
    LOG_WARN("failed to get next tuple. rc=%s", strrc(rc));
    return rc;
  }

  // 得到最终聚合后的值
  for (GroupType &group : groups_) {
    GroupValueType &group_value = get<1>(group);
    rc = evaluate(group_value);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to evaluate group value. rc=%s", strrc(rc));
      return rc;
    }
  }

  // 设置 current_group_ 指向第一个 group，所以第一次调用 next() 时不需要移动 current_group_
  current_group_ = groups_.begin();
  first_emited_  = false;
  return rc;
}

RC HashGroupByPhysicalOperator::next()
{
  if (current_group_ == groups_.end()) {
    return RC::RECORD_EOF;
  }

  if (first_emited_) {
    ++current_group_;
  } else {
    first_emited_ = true;
  }
  // 循环查找满足 HAVING 条件的分组
  while (current_group_ != groups_.end()) {
    GroupValueType &group_value = get<1>(*current_group_);

    // 应用 HAVING 过滤
    bool having_result = true;
    RC   rc            = filter(get<1>(group_value), having_result);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to evaluate HAVING condition. rc=%s", strrc(rc));
      return rc;
    }

    // 如果满足 HAVING 条件，返回该分组
    if (having_result) {
      return RC::SUCCESS;
    }

    // 否则继续下一个分组
    ++current_group_;
  }

  // 所有分组都遍历完毕
  return RC::RECORD_EOF;
}

RC HashGroupByPhysicalOperator::close()
{
  children_[0]->close();
  LOG_INFO("close group by operator");
  return RC::SUCCESS;
}

Tuple *HashGroupByPhysicalOperator::current_tuple()
{
  // 只是 get<1> , 0 没有，如果查询字段中包含 group by 字段，就从 GroupValueType 中 CompositeTuple 的第一个 ValueListTuple 获取
  if (current_group_ != groups_.end()) {
    GroupValueType &group_value = get<1>(*current_group_);
    return &get<1>(group_value);
  }
  return nullptr;
}

RC HashGroupByPhysicalOperator::find_group(const Tuple &child_tuple, GroupType *&found_group)
{
  found_group = nullptr;

  RC rc = RC::SUCCESS;

  // 计算 GROUP BY 表达式的值
  ExpressionTuple<unique_ptr<Expression>> group_by_expression_tuple(group_by_exprs_);
  ValueListTuple                          group_by_evaluated_tuple;
  group_by_expression_tuple.set_tuple(&child_tuple);
  rc = ValueListTuple::make(group_by_expression_tuple, group_by_evaluated_tuple);
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to get values from expression tuple. rc=%s", strrc(rc));
    return rc;
  }

  bool is_null_in_group = false;
  // 查找 group_by_evaluated_tuple 中是否有 NULL 值
  for (size_t i = 0; i < group_by_evaluated_tuple.cell_num(); ++i) {
    Value value;
    rc = group_by_evaluated_tuple.cell_at(i, value);
    if(OB_FAIL(rc)) {
      LOG_WARN("failed to get cell at index %zu. rc=%s", i, strrc(rc));
      return rc;
    }
    if (value.is_null()) {
      // GROUP BY 包含 NULL 值，视为单独一组
      found_group = nullptr;
      is_null_in_group = true;
      break;
    }
  }
  // 找到对应的group
  // 线性查找，可以考虑用哈希表优化
  if(!is_null_in_group){
    for (GroupType &group : groups_) {
      int compare_result = 0;
      rc                 = group_by_evaluated_tuple.compare(get<0>(group), compare_result);
      if (OB_FAIL(rc)) {
        LOG_WARN("failed to compare group by values. rc=%s", strrc(rc));
        return rc;
      }

      if (compare_result == 0) {
        found_group = &group;
        break;
      }
    }
  }

  // 如果没有找到对应的group，创建一个新的group
  if (nullptr == found_group) {
    AggregatorList aggregator_list;
    create_aggregator_list(aggregator_list);

    ValueListTuple child_tuple_to_value;
    rc = ValueListTuple::make(child_tuple, child_tuple_to_value);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to make tuple to value list. rc=%s", strrc(rc));
      return rc;
    }

    // 创建 CompositeTuple 存储保存原始数据和聚合结果，与 scalar_group_by_physical_operator 保持一致
    CompositeTuple composite_tuple;
    composite_tuple.add_tuple(make_unique<ValueListTuple>(std::move(child_tuple_to_value)));
    groups_.emplace_back(std::move(group_by_evaluated_tuple), 
                         GroupValueType(std::move(aggregator_list), std::move(composite_tuple)));
    found_group = &groups_.back();
  }

  return rc;
}