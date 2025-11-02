/* Copyright (c) 2025 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "common/type/text_type.h"

#include "common/lang/comparator.h"
#include "common/log/log.h"
#include "common/type/char_type.h"
#include "common/value.h"

int TextType::compare(const Value &left, const Value &right) const
{
  string left_str  = left.get_string();
  string right_str = right.get_string();
  return common::compare_string((void *)left_str.data(), left_str.size(), (void *)right_str.data(), right_str.size());
}

RC TextType::cast_to(const Value &val, AttrType type, Value &result) const
{
  switch (type) {
    case AttrType::TEXTS: {
      result.set_text(val.data(), val.length());
      return RC::SUCCESS;
    }
    case AttrType::CHARS: {
      result.set_string(val.data(), val.length());
      return RC::SUCCESS;
    }
    default: return RC::UNIMPLEMENTED;
  }
}

int TextType::cast_cost(AttrType type)
{
  if (type == AttrType::TEXTS) {
    return 0;
  }
  if (type == AttrType::CHARS) {
    return 1;
  }
  return INT32_MAX;
}

RC TextType::to_string(const Value &val, string &result) const
{
  result.assign(val.data(), val.length());
  return RC::SUCCESS;
}

RC TextType::set_value_from_str(Value &val, const string &data) const
{
  val.set_text(data.c_str(), data.size());
  return RC::SUCCESS;
}

void TextType::get_min_value(Value &val, int length) const
{
  // For TEXT type, we can set an empty string as the minimum value
  val.set_empty_string(length);
}
