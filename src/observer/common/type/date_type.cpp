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
#include "common/type/date_type.h"
#include "common/value.h"
#include "common/time/datetime.h"
#include <iomanip>

int DateType::compare(const Value &left, const Value &right) const
{
  ASSERT(left.attr_type() == AttrType::DATES && right.attr_type() == AttrType::DATES, "invalid type");
  return common::compare_string(
      (void *)left.value_.pointer_value_, left.length_, (void *)right.value_.pointer_value_, right.length_);
}

RC DateType ::set_value_from_str(Value &val, const string &data) const
{
  int year,month,day;
  if (sscanf(data.c_str(), "%d-%d-%d", &year, &month, &day) != 3) {
    return RC::INVALID_DATE_FORMAT;
  }
  if(is_invalid_date(year, month, day)) {
    return RC::INVALID_DATE_FORMAT;
  }

  val.set_date(year, month, day);
  return RC::SUCCESS;
}

RC DateType::cast_to(const Value &val, AttrType type, Value &result) const
{
  switch (type) {
    default: return RC::UNIMPLEMENTED;
  }
  return RC::SUCCESS;
}

int DateType::cast_cost(AttrType type)
{
  if (type == AttrType::CHARS) {
    return 0;
  }
  if (type == AttrType::DATES) {
    return 1;
  }
  return INT32_MAX;
}

RC DateType::to_string(const Value &val, string &result) const
{
  int year = val.value_.int_value_ / 10000;
  int month = (val.value_.int_value_ % 10000) / 100;
  int day = val.value_.int_value_ % 100;
  stringstream ss;
  ss << year << "-" << std::setfill('0') << std::setw(2) << month << "-" << std::setfill('0') << std::setw(2) << day;
  result = ss.str();
  return RC::SUCCESS;
}

bool DateType::is_invalid_date(int year, int month, int day) const {

  if(year < 1900 || year > 9999) {
    return true;
  }

  if (month < 1 || month > 12) {
    return true;
  }
  if (day < 1)
    return true;

  int max_day =31;
  if (month == 4 ||month == 6 || month == 9 || month == 11) {
    max_day =30;
  } else if (month == 2) {
    // leap year
    if ((0 == year % 400) || ((0 != year % 100) && 0 == year % 4)) {
      max_day =29;
    } else {
      max_day =28;
    }
  }
  return day > max_day;
}