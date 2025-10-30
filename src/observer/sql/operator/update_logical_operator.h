#pragma once

#include "sql/operator/logical_operator.h"
#include "storage/table/table.h"
#include "storage/field/field_meta.h"
#include "common/value.h"
#include "sql/stmt/update_stmt.h"
#include <vector>

/**
 * @brief 逻辑更新算子
 * @details 表示对从子算子获取的数据行进行更新的意图
 */
class UpdateLogicalOperator : public LogicalOperator
{
public:
  // 旧构造函数：单字段更新（向后兼容）
  UpdateLogicalOperator(Table *table, const FieldMeta *field, Value value)
      : table_(table)
  {
    UpdateFieldInfo info;
    info.field = field;
    info.value = std::move(value);
    update_fields_.push_back(std::move(info));
  }

  // 新构造函数：多字段更新
  UpdateLogicalOperator(Table *table, std::vector<UpdateFieldInfo> fields)
      : table_(table), update_fields_(std::move(fields))
  {}

  LogicalOperatorType type() const override { return LogicalOperatorType::UPDATE; }

  Table *table() const { return table_; }
  
  // 获取所有更新字段
  const std::vector<UpdateFieldInfo> &update_fields() const { return update_fields_; }
  int update_field_count() const { return static_cast<int>(update_fields_.size()); }
  
  // 向后兼容接口
  const FieldMeta *updated_field() const 
  { 
    return update_fields_.empty() ? nullptr : update_fields_[0].field;
  }
  const Value &new_value() const 
  { 
    static Value empty_value;
    return update_fields_.empty() ? empty_value : update_fields_[0].value;
  }

private:
  Table *table_;
  std::vector<UpdateFieldInfo> update_fields_;
};