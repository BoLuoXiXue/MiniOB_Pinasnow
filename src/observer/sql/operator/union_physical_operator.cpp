#include "sql/operator/union_physical_operator.h"
#include "common/log/log.h"

UnionPhysicalOperator::UnionPhysicalOperator(bool is_all)
  : is_all_(is_all), active_child_idx_(0)
{
}

RC UnionPhysicalOperator::open(Trx *trx)
{
  if (children_.size() != 2) {
    LOG_WARN("Union operator should have exactly two children");
    return RC::INTERNAL;
  }
  for (auto &child : children_) {
    RC rc = child->open(trx);
    if (RC::SUCCESS != rc) {
      LOG_WARN("failed to open child operator for union", strrc(rc));
      return rc;
    }
  }
  active_child_idx_ = 0;
  return RC::SUCCESS;
}

RC UnionPhysicalOperator::next()
{
  return is_all_ ? next_for_union_all() : next_for_union_distinct();
}

RC UnionPhysicalOperator::next_for_union_all()
{
  while (active_child_idx_ < children_.size()) {
    RC rc = children_[active_child_idx_]->next();
    if (RC::SUCCESS == rc) {
      return RC::SUCCESS;
    } else if (RC::RECORD_EOF == rc) {
      active_child_idx_++;
      continue;
    } else {
      LOG_WARN("child operator returned an error", strrc(rc));
      return rc;
    }
  }
  active_child_idx_ = -1;
  return RC::RECORD_EOF;
}

RC UnionPhysicalOperator::next_for_union_distinct()
{
  while (active_child_idx_ < children_.size()) {
    RC rc = children_[active_child_idx_]->next();

    if (RC::SUCCESS == rc) {
      Tuple* tuple = children_[active_child_idx_]->current_tuple();
      if (nullptr == tuple) {
        LOG_WARN("child returned success but tuple is null");
        return RC::INTERNAL;
      }
      
      std::vector<Value> values;
      int cell_count = tuple->cell_num();
      values.reserve(cell_count);
      for (int i = 0; i < cell_count; ++i) {
        Value val;
        if (RC::SUCCESS != tuple->cell_at(i, val)) {
            LOG_WARN("failed to get value from tuple cell");
            return RC::INTERNAL;
        }
        values.push_back(val);
      }

      if (distinct_set_.find(values) == distinct_set_.end()) {
        auto insert_result = distinct_set_.insert(std::move(values));
        
        current_distinct_values_ = *insert_result.first;
        current_distinct_tuple_.set_cells(current_distinct_values_);
        
        // 通过迭代 tuple 的每个 cell 来手动构建 schema
        vector<TupleCellSpec> specs;
        specs.reserve(cell_count);
        for (int i = 0; i < cell_count; i++) {
            TupleCellSpec spec;
            if (RC::SUCCESS == tuple->spec_at(i, spec)) {
                specs.push_back(spec);
            }
        }
        current_distinct_tuple_.set_names(specs);

        return RC::SUCCESS;
      }
      continue;

    } else if (RC::RECORD_EOF == rc) {
      active_child_idx_++;
      continue;
    } else {
      LOG_WARN("child operator returned an error", strrc(rc));
      return rc;
    }
  }
  active_child_idx_ = -1;
  return RC::RECORD_EOF;
}

RC UnionPhysicalOperator::close()
{
  for (auto &child : children_) {
    child->close();
  }
  distinct_set_.clear();
  current_distinct_values_.clear();
  return RC::SUCCESS;
}

Tuple* UnionPhysicalOperator::current_tuple()
{
  if (is_all_) {
      if (active_child_idx_ >= 0 && active_child_idx_ < children_.size()) {
          return children_[active_child_idx_]->current_tuple();
      }
      return nullptr;
  } else {
      return &current_distinct_tuple_;
  }
}

RC UnionPhysicalOperator::tuple_schema(TupleSchema &schema) const
{
  if (children_.empty()) {
    return RC::INTERNAL;
  }
  return children_[0]->tuple_schema(schema);
}