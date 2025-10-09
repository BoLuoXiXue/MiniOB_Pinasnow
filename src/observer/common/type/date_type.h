#pragma once

#include "common/type/data_type.h"

/**
 * @brief 日期类型
 * @ingroup DataType
 */
class DateType : public DataType
{
public:
  DateType() : DataType(AttrType::DATES) {}
  virtual ~DateType() = default;

  // 比较两个日期值
  int compare(const Value &left, const Value &right) const override;

  // 从字符串'YYYY-MM-DD'格式设置日期值，包含合法性校验
  RC set_value_from_str(Value &val, const string &data) const override;

  // 将日期值转换为字符串
  RC to_string(const Value &val, string &result) const override;
};