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
  if (value.is_null()) {
    return RC::SUCCESS;
  }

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
  result = value_;
  return RC::SUCCESS;
}


// 下面代码为其他聚合函数的示例实现，已被注释掉。如需使用，请取消注释并参考 SumAggregator 的实现方式。

// RC CountAggregator::accumulate(const Value &value)
// {
//   // COUNT(column) 忽略 NULL 值
//   if (value.is_null()) {
//     return RC::SUCCESS;
//   }
//   // 如果是第一次累加，初始化为1
//   if (value_.attr_type() == AttrType::UNDEFINED) {
//     value_.set_int(1);
//     return RC::SUCCESS;
//   }
//   // 否则，计数值加一
//   value_.set_int(value_.get_int() + 1);
//   return RC::SUCCESS;
// }

// RC CountAggregator::evaluate(Value& result)
// {
//   // 如果从未累加过（例如，所有输入都是NULL），COUNT(column) 的结果是 0
//   if (value_.attr_type() == AttrType::UNDEFINED) {
//     result.set_int(0);
//   } else {
//     result = value_;
//   }
//   return RC::SUCCESS;
// }

// RC AvgAggregator::accumulate(const Value &value)
// {
//   if (value.is_null()) {
//     return RC::SUCCESS;
//   }
//   count_++;
//   if (value_.attr_type() == AttrType::UNDEFINED) {
//     // AVG 的累加过程与 SUM 相同
//     value_ = value;
//     return RC::SUCCESS;
//   }
//   Value::add(value, value_, value_);
//   return RC::SUCCESS;
// }

// RC AvgAggregator::evaluate(Value& result)
// {
//   if (value_.attr_type() == AttrType::UNDEFINED) {
//     // 如果没有非 NULL 的输入，AVG 的结果是 NULL
//     result = Value::CreateNullValue(AttrType::FLOATS);
//     return RC::SUCCESS;
//   }
//   // 计算平均值: SUM / COUNT
//   Value count_val(count_);
//   // 强制结果为浮点数
//   result.set_type(AttrType::FLOATS);
//   return Value::divide(value_, count_val, result);
// }

// RC MaxAggregator::accumulate(const Value &value)
// {
//   if (value.is_null()) {
//     return RC::SUCCESS;
//   }
//   if (value_.attr_type() == AttrType::UNDEFINED || value.compare(value_) > 0) {
//     value_ = value;
//   }
//   return RC::SUCCESS;
// }

// RC MaxAggregator::evaluate(Value& result)
// {
//   if (value_.attr_type() == AttrType::UNDEFINED) {
//     // 如果没有非 NULL 的输入，MAX 的结果是 NULL
//     result = Value::CreateNullValue(AttrType::UNDEFINED);
//   } else {
//     result = value_;
//   }
//   return RC::SUCCESS;
// }

// RC MinAggregator::accumulate(const Value &value)
// {
//   if (value.is_null()) {
//     return RC::SUCCESS;
//   }
//   if (value_.attr_type() == AttrType::UNDEFINED || value.compare(value_) < 0) {
//     value_ = value;
//   }
//   return RC::SUCCESS;
// }

// RC MinAggregator::evaluate(Value& result)
// {
//   if (value_.attr_type() == AttrType::UNDEFINED) {
//     // 如果没有非 NULL 的输入，MIN 的结果是 NULL
//     result = Value::CreateNullValue(AttrType::UNDEFINED);
//   } else {
//     result = value_;
//   }
//   return RC::SUCCESS;
// }
