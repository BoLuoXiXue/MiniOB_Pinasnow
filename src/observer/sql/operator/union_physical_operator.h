#pragma once

#include "sql/operator/physical_operator.h"
#include "common/lang/unordered_set.h"
#include "sql/expr/expression_tuple.h"
#include "common/value.h"
#include <vector> // 确保包含 vector 头文件

// 用于哈希集合的自定义哈希函数 - 针对 vector<Value>
struct VectorValueHash {
    std::size_t operator()(const std::vector<Value>& vec) const {
        std::size_t seed = vec.size();
        for (const auto& val : vec) {
            seed ^= val.hash() + 0x9e3779b9 + (seed << 6) + (seed >> 2);
        }
        return seed;
    }
};

class UnionPhysicalOperator : public PhysicalOperator
{
public:
  UnionPhysicalOperator(bool is_all);
  ~UnionPhysicalOperator() override = default;

  PhysicalOperatorType type() const override { return PhysicalOperatorType::UNION; }

  RC open(Trx *trx) override;
  RC next() override;
  RC close() override;

  Tuple *current_tuple() override;
  RC tuple_schema(TupleSchema &schema) const override;

private:
  RC next_for_union_all();
  RC next_for_union_distinct();

private:
  bool is_all_;
  int active_child_idx_;
  
  unordered_set<std::vector<Value>, VectorValueHash> distinct_set_;
  
  std::vector<Value> current_distinct_values_;
  ValueListTuple current_distinct_tuple_;
};