/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "common/lang/comparator.h"
#include "common/log/log.h"
#include "common/type/char_type.h"
#include "common/type/date_type.h"
#include "common/value.h"

int CharType::compare(const Value &left, const Value &right) const
{
  // 本来应该只能同类型比较，但 group by 情况下会出现和 NULL 比较的情况，这时只要不返回0即可
  // 左值一定是 CHAR 类型，只有右值可能是 NULL
  if(right.is_null()){
    return 1;
  }
  string left_str  = left.get_string();
  string right_str = right.get_string();
  return common::compare_string((void *)left_str.data(), left_str.size(), (void *)right_str.data(), right_str.size());
}

RC CharType::set_value_from_str(Value &val, const string &data) const
{
  val.set_string(data.c_str());
  return RC::SUCCESS;
}

RC CharType::cast_to(const Value &val, AttrType type, Value &result) const
{
  switch (type) {
    case AttrType::TEXTS: {
      result.set_text(val.value_.pointer_value_, val.length_);
      return RC::SUCCESS;
    }
    case AttrType::DATES: {
      return DateType().set_value_from_str(result, string(val.value_.pointer_value_));
    }
    case AttrType::NULLS:{
      result.set_null();
      break;
    }
    case AttrType::INTS: {
      int int_value = atoi(val.value_.pointer_value_);
      result.set_int(int_value);
      break;
    }
    case AttrType::FLOATS: {
      float float_value = atof(val.value_.pointer_value_);
      result.set_float(float_value);
      break;
    }
    default: return RC::UNIMPLEMENTED;
  }
  return RC::SUCCESS;
}

int CharType::cast_cost(AttrType type)
{
  if (type == AttrType::CHARS) {
    return 0;
  }
  // 增加 DATES 、NULLS、TEXTS、INTS/FLOATS 四种类型的转换成本
  else if (type == AttrType::TEXTS) {
    return 1;
  } else if (type == AttrType::DATES) {
    return 1;
  } else if (type == AttrType::NULLS) {
    return 1;
    // 字符串和数字比较，则字符串转为数字
  } else if (type == AttrType::INTS || type == AttrType::FLOATS) {
    return 1;
  }
  return INT32_MAX;
}

RC CharType::to_string(const Value &val, string &result) const
{
  stringstream ss;
  ss << val.value_.pointer_value_;
  result = ss.str();
  return RC::SUCCESS;
}

void CharType::get_min_value(Value &val, int length) const
{
  // For CHAR type, we can set an empty string with specified length as the minimum value
  val.set_empty_string(length);
}