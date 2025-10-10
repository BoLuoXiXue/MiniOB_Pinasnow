#include "common/lang/comparator.h"
#include "common/log/log.h"
#include "common/type/char_type.h"
#include "common/value.h"

int CharType::compare(const Value &left, const Value &right) const
{
  ASSERT(left.attr_type() == AttrType::CHARS && right.attr_type() == AttrType::CHARS, "invalid type");
  return common::compare_string(
      (void *)left.value_.pointer_value_, left.length_, (void *)right.value_.pointer_value_, right.length_);
}

RC CharType::set_value_from_str(Value &val, const string &data) const
{
  val.set_string(data.c_str());
  return RC::SUCCESS;
}

RC CharType::cast_to(const Value &val, AttrType type, Value &result) const
{
  switch (type) {
    case AttrType::DATES: {
      // 调用 DateType 中实现的从字符串设置值的函数
      // 这会复用日期格式的解析和合法性校验逻辑
      return DataType::type_instance(AttrType::DATES)->set_value_from_str(result, val.get_string());
    }
    // 这里可以为将来支持 CHARS -> INT, CHARS -> FLOAT 添加转换逻辑
    // case AttrType::INTS: { ... }
    // case AttrType::FLOATS: { ... }
    default:
      // 对于其他所有不支持的转换，返回更明确的 UNIMPLEMENTED
      return RC::UNIMPLEMENTED;
  }
  // 理论上不会执行到这里，但为了编译器满意，保留它
  return RC::SUCCESS;
}

int CharType::cast_cost(AttrType type)
{
  // 告诉优化器类型转换的成本
  if (type == AttrType::CHARS) {
    return 0; // 同类型转换，成本为0
  } else if (type == AttrType::DATES) {
    return 1; // CHARS -> DATES 是一个合法的隐式转换，成本设为一个较小的值
  }
  // 对于其他不支持的转换，成本为无穷大
  return INT32_MAX;
}

RC CharType::to_string(const Value &val, string &result) const
{
  // 这里需要确保 val.value_.pointer_value_ 不是 nullptr
  if (val.value_.pointer_value_ == nullptr) {
    result = "NULL"; // 或者空字符串，取决于系统如何定义
  } else {
    result = val.value_.pointer_value_;
  }
  return RC::SUCCESS;
}