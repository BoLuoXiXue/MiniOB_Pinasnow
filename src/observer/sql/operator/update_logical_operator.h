#pragma once

#include "sql/operator/logical_operator.h"
#include "storage/table/table.h"
#include "storage/field/field_meta.h"
#include "common/value.h"

/**
 * @brief 逻辑更新算子
 * @details 表示对从子算子获取的数据行进行更新的意图
 */
class UpdateLogicalOperator : public LogicalOperator
{
public:
  UpdateLogicalOperator(Table *table, const FieldMeta *field, Value value)
      : table_(table),
        updated_field_(field),
        new_value_(std::move(value))
  {}

  LogicalOperatorType type() const override { return LogicalOperatorType::UPDATE; }

  Table *table() const { return table_; }
  const FieldMeta *updated_field() const { return updated_field_; }
  const Value &new_value() const { return new_value_; }

private:
  Table *table_;
  const FieldMeta *updated_field_;
  Value new_value_;
};