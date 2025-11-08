#include "sql/operator/limit_logical_operator.h"

LimitLogicalOperator::LimitLogicalOperator(int limit_count)
  : limit_count_(limit_count)
{
}
