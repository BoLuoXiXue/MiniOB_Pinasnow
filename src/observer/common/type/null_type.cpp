/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "common/log/log.h"
#include "common/type/null_type.h"
#include "common/value.h"

int NullType::compare(const Value &left, const Value &right) const
{
  // group by 情况下会出现和 NULL 比较的情况，这里需要返回0，进行正确分组
  if (right.is_null()) {
    return 0;
  }
  // NULL 类型和其他类型比较返回特殊值即可，在 comparisionexpr 中进行处理
  return INT32_MAX;
}

RC NullType::add(const Value &left, const Value &right, Value &result) const
{
  // NULL 与任何值运算结果都是 NULL
  result.set_null();
  return RC::SUCCESS;
}

RC NullType::subtract(const Value &left, const Value &right, Value &result) const
{
  result.set_null();
  return RC::SUCCESS;
}

RC NullType::multiply(const Value &left, const Value &right, Value &result) const
{
  result.set_null();
  return RC::SUCCESS;
}

RC NullType::divide(const Value &left, const Value &right, Value &result) const
{
  result.set_null();
  return RC::SUCCESS;
}

RC NullType::negative(const Value &val, Value &result) const
{
  result.set_null();
  return RC::SUCCESS;
}

RC NullType::cast_to(const Value &val, AttrType type, Value &result) const
{
  // NULL 转换为任何类型都是 NULL，但我设置其转换代价为无穷，不可能发生这种转换
  result.set_null();
  return RC::SUCCESS;
}

int NullType::cast_cost(AttrType type)
{
  // NULL 不能转换成任何类型，除非是 NULL 自身
  if (type == AttrType::NULLS) {
    return 0;
  }
  return INT32_MAX;
}

// 这个函数只在 load data from file 时会用到
RC NullType::set_value_from_str(Value &val, const string &data) const
{
  // 从字符串 "NULL" 或者 "null"，设置为 NULL 值
  if (strcasecmp(data.c_str(), "NULL") == 0 || strcasecmp(data.c_str(), "null") == 0) {
    val.set_null();
    return RC::SUCCESS;
  }
  return RC::INVALID_ARGUMENT;
}

RC NullType::to_string(const Value &val, string &result) const
{
  result = "NULL";
  return RC::SUCCESS;
}