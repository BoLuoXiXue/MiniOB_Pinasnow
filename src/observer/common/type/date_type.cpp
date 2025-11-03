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
#include "common/lang/sstream.h"
#include "common/lang/iomanip.h"
#include "common/log/log.h"
#include "common/type/date_type.h"
#include "common/value.h"
#include "common/time/datetime.h"

int DateType::compare(const Value &left, const Value &right) const
{
  // 本来应该只能同类型比较，但 group by 情况下会出现和 NULL 比较的情况，这时只要不返回0即可
  if(right.is_null()) {
    return 1;
  }
  ASSERT(left.attr_type() == AttrType::DATES && right.attr_type() == AttrType::DATES, "invalid type");
  return common::compare_int((void *)&left.value_.int_value_, (void *)&right.value_.int_value_);
}

RC DateType::set_value_from_str(Value &val, const string &data) const
{
  int year, month, day;
  // 通过格式控制字符串解析源字符串，成功匹配或部分匹配返回匹配的字段数量，完全失败则返回EOF
  // 这里的日期格式没有要求固定为两位或四位，可以是'2023-8-5'这种形式
  if (sscanf(data.c_str(), "%d-%d-%d", &year, &month, &day) != 3) {
    return RC::INVALID_ARGUMENT;
  }

  if (common::is_invalid_date(year, month, day)) {
    return RC::INVALID_ARGUMENT;
  }

  val.set_date(year, month, day);
  return RC::SUCCESS;
}

RC DateType::cast_to(const Value &val, AttrType type, Value &result) const
{
  switch (type) {
    case AttrType::NULLS: {
      result.set_null();
      break;
    }
    default: return RC::UNIMPLEMENTED;
  }
  return RC::SUCCESS;
}

int DateType::cast_cost(AttrType type)
{
  if (type == AttrType::DATES) {
    return 0;
  }
  else if (type == AttrType::NULLS) {
    return 1;
  }
  return INT32_MAX;
}

RC DateType::to_string(const Value &val, string &result) const
{
  int          year  = val.value_.int_value_ / 10000;
  int          month = val.value_.int_value_ % 10000 / 100;
  int          day   = val.value_.int_value_ % 100;
  stringstream ss;
  ss << year << "-" << setfill('0') << setw(2) << month << "-" << setw(2) << day;
  result = ss.str();
  return RC::SUCCESS;
}

void DateType::get_min_value(Value &val) const
{
  // 使用 0 (表示 0000-00-00) 作为 NULL 的最小值表示
  // 这是一个无效日期，不可能在正常数据中出现
  val.set_date(0);
}