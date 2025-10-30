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
// Created by Wangyunlai on 2024/05/29.
//

#include "sql/expr/aggregator.h"
#include "common/log/log.h"

RC SumAggregator::accumulate(const Value &value)
{
  // SUM 函数忽略 NULL 值
  if (value.is_null()) {
    return RC::SUCCESS;
  }

  // 初始化聚合结果值
  if (value_.attr_type() == AttrType::UNDEFINED) {
    value_ = value;
    return RC::SUCCESS;
  }
  
  ASSERT(value.attr_type() == value_.attr_type(), "type mismatch. value type: %s, value_.type: %s", 
        attr_type_to_string(value.attr_type()), attr_type_to_string(value_.attr_type()));
  
  Value::add(value, value_, value_);
  return RC::SUCCESS;
}

RC SumAggregator::evaluate(Value& result)
{
  if (value_.attr_type() == AttrType::UNDEFINED) {
    // 如果没有非 NULL 值，返回 NULL
    result.set_null();
    return RC::SUCCESS;
  }
  result = value_;
  return RC::SUCCESS;
}

////////////////////////////////////////////////////////////////////////////////
// CountAggregator Implementation

RC CountAggregator::accumulate(const Value &value)
{
  // COUNT 函数忽略 NULL 值
  if (!value.is_null()) {
    count_++;
  }
  return RC::SUCCESS;
}

RC CountAggregator::evaluate(Value &result)
{
  // 返回计数结果
  // 即使所有值都是 NULL，也返回 0（不返回 NULL）
  result.set_int(count_);
  return RC::SUCCESS;
}

////////////////////////////////////////////////////////////////////////////////
// AvgAggregator Implementation

RC AvgAggregator::accumulate(const Value &value)
{
  // AVG 函数忽略 NULL 值
  if (value.is_null()) {
    return RC::SUCCESS;
  }

  // 初始化累加和
  if (value_.attr_type() == AttrType::UNDEFINED) {
    value_   = value;
    count_ = 1;
    return RC::SUCCESS;
  }

  // 类型检查
  ASSERT(value.attr_type() == value_.attr_type(),
         "type mismatch. value type: %s, value_.type: %s",
         attr_type_to_string(value.attr_type()),
         attr_type_to_string(value_.attr_type()));

  // 累加
  Value::add(value, value_, value_);
  count_++;

  return RC::SUCCESS;
}

RC AvgAggregator::evaluate(Value &result)
{
  // 如果没有非 NULL 值，返回 NULL
  if (count_ == 0) {
    result.set_null();
    return RC::SUCCESS;
  }

  // 计算平均值：sum / count
  // 创建 count 的 Value 对象，进行除法运算
  Value count_value;
  count_value.set_int(count_);

  // AVG 结果始终为 FLOAT 类型
  result.set_type(AttrType::FLOATS);
  // 若 value_ 为 INT，则在 Float 类型的 divide 函数中会调用 get_float 函数转换为 Float 参与计算
  return Value::divide(value_, count_value, result);
}

////////////////////////////////////////////////////////////////////////////////
// MaxAggregator Implementation

RC MaxAggregator::accumulate(const Value &value)
{
  // MAX 函数忽略 NULL 值
  if (value.is_null()) {
    return RC::SUCCESS;
  }

  // 第一个非 NULL 值直接设置
  if (value_.attr_type() == AttrType::UNDEFINED) {
    value_ = value;
    return RC::SUCCESS;
  }

  // 类型检查
  ASSERT(value.attr_type() == value_.attr_type(),
         "type mismatch. value type: %s, value_.type: %s",
         attr_type_to_string(value.attr_type()),
         attr_type_to_string(value_.attr_type()));

  // 比较并更新最大值
  if (value.compare(value_) > 0) {
    value_ = value;
  }

  return RC::SUCCESS;
}

RC MaxAggregator::evaluate(Value &result)
{
  // 如果没有非 NULL 值，返回 NULL
  if (value_.attr_type() == AttrType::UNDEFINED) {
    // 如果没有非 NULL 值，返回 NULL
    result.set_null();
    return RC::SUCCESS;
  }

  result = value_;
  return RC::SUCCESS;
}

////////////////////////////////////////////////////////////////////////////////
// MinAggregator Implementation

RC MinAggregator::accumulate(const Value &value)
{
  // MIN 函数忽略 NULL 值
  if (value.is_null()) {
    return RC::SUCCESS;
  }

  // 第一个非 NULL 值直接设置
  if (value_.attr_type() == AttrType::UNDEFINED) {
    value_ = value;
    return RC::SUCCESS;
  }

  // 类型检查
  ASSERT(value.attr_type() == value_.attr_type(),
         "type mismatch. value type: %s, value_.type: %s",
         attr_type_to_string(value.attr_type()),
         attr_type_to_string(value_.attr_type()));

  // 比较并更新最小值
  if (value.compare(value_) < 0) {
    value_ = value;
  }

  return RC::SUCCESS;
}

RC MinAggregator::evaluate(Value &result)
{
  // 如果没有非 NULL 值，返回 NULL
  if (value_.attr_type() == AttrType::UNDEFINED) {
    // 如果没有非 NULL 值，返回 NULL
    result.set_null();
    return RC::SUCCESS;
  }

  result = value_;
  return RC::SUCCESS;
}