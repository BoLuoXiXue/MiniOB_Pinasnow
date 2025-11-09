#include "sql/operator/limit_physical_operator.h"

LimitPhysicalOperator::LimitPhysicalOperator(int limit_count)
  : limit_count_(limit_count < 0 ? -1 : limit_count)
{
}

RC LimitPhysicalOperator::open(Trx *trx)
{
  return open(trx, nullptr);
}

RC LimitPhysicalOperator::open(Trx *trx, Tuple *outer_tuple)
{
  returned_count_ = 0;
  if (children_.empty()) {
    return RC::SUCCESS;
  }
  return children_[0]->open(trx, outer_tuple);
}

RC LimitPhysicalOperator::next()
{
  if (limit_count_ >= 0 && returned_count_ >= limit_count_) {
    return RC::RECORD_EOF;
  }

  if (children_.empty()) {
    return RC::RECORD_EOF;
  }

  RC rc = children_[0]->next();
  if (rc != RC::SUCCESS) {
    return rc;
  }

  ++returned_count_;
  return RC::SUCCESS;
}

RC LimitPhysicalOperator::close()
{
  if (!children_.empty()) {
    children_[0]->close();
  }
  return RC::SUCCESS;
}

Tuple *LimitPhysicalOperator::current_tuple()
{
  if (children_.empty()) {
    return nullptr;
  }
  return children_[0]->current_tuple();
}

RC LimitPhysicalOperator::tuple_schema(TupleSchema &schema) const
{
  if (children_.empty()) {
    return RC::SUCCESS;
  }
  return children_[0]->tuple_schema(schema);
}
