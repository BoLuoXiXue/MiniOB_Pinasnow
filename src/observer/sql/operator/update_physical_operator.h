#pragma once

#include "sql/operator/physical_operator.h"
#include "storage/table/table.h"
#include "storage/field/field_meta.h"
#include "common/value.h"

/**
 * @brief 物理更新算子
 * @details 执行更新操作的物理算子
 */
class UpdatePhysicalOperator : public PhysicalOperator
{
public:
  UpdatePhysicalOperator(Table *table, const FieldMeta *field, Value value);
  ~UpdatePhysicalOperator() = default;

  PhysicalOperatorType type() const override { return PhysicalOperatorType::UPDATE; }
  string name() const override { return "UPDATE"; }

  RC open(Trx *trx) override;
  RC next() override;
  RC close() override;

private:
  Table *table_;
  const FieldMeta *updated_field_;
  Value new_value_;
  Trx *trx_ = nullptr;
  int updated_rows_ = 0;
};