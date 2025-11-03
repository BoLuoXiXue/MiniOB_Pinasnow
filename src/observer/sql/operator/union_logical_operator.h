#pragma once

#include "sql/operator/logical_operator.h"

class UnionLogicalOperator : public LogicalOperator
{
public:
  UnionLogicalOperator(bool is_all) : is_all_(is_all) {}
  ~UnionLogicalOperator() override = default;

  LogicalOperatorType type() const override { return LogicalOperatorType::UNION; }

  bool is_all() const { return is_all_; }

private:
  bool is_all_; // 标志是 UNION 还是 UNION ALL
};