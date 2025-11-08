#pragma once

#include "sql/operator/logical_operator.h"

/**
 * @brief LIMIT 逻辑算子
 */
class LimitLogicalOperator : public LogicalOperator
{
public:
  explicit LimitLogicalOperator(int limit_count);
  ~LimitLogicalOperator() override = default;

  LogicalOperatorType type() const override { return LogicalOperatorType::LIMIT; }
  OpType              get_op_type() const override { return OpType::LOGICALLIMIT; }

  int limit_count() const { return limit_count_; }

private:
  int limit_count_;
};
