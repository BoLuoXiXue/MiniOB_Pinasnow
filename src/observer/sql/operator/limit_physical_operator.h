#pragma once

#include "sql/operator/physical_operator.h"

/**
 * @brief LIMIT 物理算子
 */
class LimitPhysicalOperator : public PhysicalOperator
{
public:
  explicit LimitPhysicalOperator(int limit_count);
  ~LimitPhysicalOperator() override = default;

  PhysicalOperatorType type() const override { return PhysicalOperatorType::LIMIT; }
  OpType               get_op_type() const override { return OpType::LIMIT; }

  RC open(Trx *trx) override;
  RC open(Trx *trx, Tuple *outer_tuple) override;
  RC next() override;
  RC close() override;

  Tuple *current_tuple() override;
  RC tuple_schema(TupleSchema &schema) const override;

private:
  int limit_count_;
  int returned_count_ = 0;
};
