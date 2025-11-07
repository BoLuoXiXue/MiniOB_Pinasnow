/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "sql/operator/hash_join_physical_operator.h"
#include "sql/expr/tuple.h"
#include "common/log/log.h"

HashJoinPhysicalOperator::HashJoinPhysicalOperator() {}

RC HashJoinPhysicalOperator::open(Trx *trx) { return open(trx, nullptr); }

RC HashJoinPhysicalOperator::open(Trx *trx, Tuple *outer_tuple)
{
  if (children_.size() != 2) {
    LOG_WARN("hash join operator should have 2 children");
    return RC::INTERNAL;
  }

  outer_tuple_ = outer_tuple;
  trx_         = trx;

  left_  = children_[0].get();
  right_ = children_[1].get();

  // 提取连接键
  RC rc = extract_join_keys(left_join_keys_, right_join_keys_);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to extract join keys. rc=%s", strrc(rc));
    return rc;
  }

  if (left_join_keys_.empty()) {
    LOG_WARN("no equi-join conditions found for hash join");
    return RC::INTERNAL;
  }

  // 打开右表（构建端）
  rc = right_->open(trx, outer_tuple);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to open right operator. rc=%s", strrc(rc));
    return rc;
  }

  // 构建哈希表
  rc = build_hash_table();
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to build hash table. rc=%s", strrc(rc));
    right_->close();
    return rc;
  }

  // 关闭右表
  rc = right_->close();
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to close right operator after building hash table. rc=%s", strrc(rc));
    return rc;
  }

  // 打开左表（探测端）
  rc = left_->open(trx, outer_tuple);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to open left operator. rc=%s", strrc(rc));
    return rc;
  }

  build_done_           = true;
  current_bucket_       = nullptr;
  current_bucket_index_ = 0;

  return RC::SUCCESS;
}

RC HashJoinPhysicalOperator::next()
{
  if (!build_done_) {
    LOG_WARN("hash table not built yet");
    return RC::INTERNAL;
  }

  RC rc = RC::SUCCESS;

  while (true) {
    // 如果当前桶还有未遍历的tuple
    if (current_bucket_ != nullptr && current_bucket_index_ < current_bucket_->size()) {
      right_tuple_ = (*current_bucket_)[current_bucket_index_].get();
      joined_tuple_.set_right(right_tuple_);
      current_bucket_index_++;

      // 检查连接键是否匹配
      // 对于 NULL 值，即使 哈希匹配 了，keys_match 也会返回 false，这样可以避免错误的连接
      bool keys_matched = false;
      rc                = keys_match(left_tuple_, right_tuple_, keys_matched);
      if (rc != RC::SUCCESS) {
        LOG_WARN("failed to check keys match. rc=%s", strrc(rc));
        return rc;
      }

      if (!keys_matched) {
        continue;  // 哈希冲突，继续下一个
      }

      // 检查非等值条件
      bool filter_result = false;
      rc                 = filter_non_equi_conditions(filter_result);
      if (rc != RC::SUCCESS) {
        LOG_WARN("failed to filter non-equi conditions. rc=%s", strrc(rc));
        return rc;
      }

      if (filter_result) {
        return RC::SUCCESS;
      }

      continue;  // 不满足非等值条件，继续下一个
    }

    // 当前桶已遍历完，获取左表下一条记录
    rc = left_->next();
    if (rc != RC::SUCCESS) {
        LOG_WARN("failed to get next left tuple. rc=%s", strrc(rc));
      return rc;  // RC::RECORD_EOF 或其他错误
    }

    left_tuple_ = left_->current_tuple();
    joined_tuple_.set_left(left_tuple_);

    // 计算左表tuple的哈希值
    size_t hash_value = 0;
    rc                = compute_hash(left_tuple_, left_join_keys_, hash_value);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to compute hash for left tuple. rc=%s", strrc(rc));
      return rc;
    }

    // 在哈希表中查找对应的桶
    auto it = hash_table_.find(hash_value);
    if (it == hash_table_.end()) {
      // 没有匹配的记录，继续下一条左表记录
      current_bucket_ = nullptr;
      continue;
    }

    // 找到匹配的桶，开始遍历
    current_bucket_       = &(it->second);
    current_bucket_index_ = 0;
  }

  return RC::RECORD_EOF;
}

RC HashJoinPhysicalOperator::close()
{
  RC rc = left_->close();
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to close left operator. rc=%s", strrc(rc));
  }

  // 清理哈希表
  hash_table_.clear();
  build_done_           = false;
  current_bucket_       = nullptr;
  current_bucket_index_ = 0;

  return rc;
}

Tuple *HashJoinPhysicalOperator::current_tuple() { return &joined_tuple_; }

RC HashJoinPhysicalOperator::build_hash_table()
{
  RC rc = RC::SUCCESS;

  // 先获取右表的第一条记录来检测连接键的方向
  rc = right_->next();
  if (rc == RC::RECORD_EOF) {
    // 右表为空，直接返回成功
    LOG_TRACE("right table is empty");
    return RC::SUCCESS;
  }
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get first record from right table. rc=%s", strrc(rc));
    return rc;
  }

  Tuple *first_right_tuple = right_->current_tuple();
  if (first_right_tuple == nullptr) {
    LOG_WARN("right tuple is null");
    return RC::INTERNAL;
  }

  // 尝试使用 right_join_keys_ 对右表记录求值
  bool can_eval_right_keys = true;
  for (Expression *expr : right_join_keys_) {
    Value value;
    rc = expr->get_value(*first_right_tuple, value);
    if (rc != RC::SUCCESS) {
        if(rc == RC::NOTFOUND)
            can_eval_right_keys = false;
        else {
            LOG_WARN("failed to get value from right join key expression. rc=%s", strrc(rc));
            return rc;
        }
      break;
    }
  }

  // 如果无法对 right_join_keys_ 求值，说明键的方向反了，需要交换
  if (!can_eval_right_keys) {
    LOG_TRACE("swapping left and right join keys");
    std::swap(left_join_keys_, right_join_keys_);
  }

  // 处理第一条记录
  size_t hash_value = 0;
  rc                = compute_hash(first_right_tuple, right_join_keys_, hash_value);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to compute hash for first right tuple. rc=%s", strrc(rc));
    return rc;
  }

  auto value_tuple = make_unique<ValueListTuple>();
  rc               = ValueListTuple::make(*first_right_tuple, *value_tuple);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to create value tuple from first right tuple. rc=%s", strrc(rc));
    return rc;
  }

  hash_table_[hash_value].push_back(std::move(value_tuple));

  // 继续处理剩余记录
  while (RC::SUCCESS == (rc = right_->next())) {
    Tuple *right_tuple = right_->current_tuple();
    if (right_tuple == nullptr) {
      LOG_WARN("right tuple is null");
      return RC::INTERNAL;
    }

    // 计算右表tuple的哈希值
    hash_value = 0;
    rc         = compute_hash(right_tuple, right_join_keys_, hash_value);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to compute hash for right tuple. rc=%s", strrc(rc));
      return rc;
    }

    // 创建 ValueListTuple 存储右表数据
    value_tuple = make_unique<ValueListTuple>();
    rc          = ValueListTuple::make(*right_tuple, *value_tuple);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to create value tuple from right tuple. rc=%s", strrc(rc));
      return rc;
    }

    // 将tuple加入哈希表
    hash_table_[hash_value].push_back(std::move(value_tuple));
  }

  if (rc != RC::RECORD_EOF) {
    LOG_WARN("failed to scan right table. rc=%s", strrc(rc));
    return rc;
  }

  LOG_TRACE("hash table built with %zu buckets, keys_swapped=%d", hash_table_.size(), !can_eval_right_keys);
  return RC::SUCCESS;
}

RC HashJoinPhysicalOperator::extract_join_keys(vector<Expression *> &left_keys, vector<Expression *> &right_keys)
{
  left_keys.clear();
  right_keys.clear();
  non_equi_predicates_.clear();

  for (auto &predicate : predicates_) {
    if (predicate->type() != ExprType::COMPARISON) {
      non_equi_predicates_.push_back(predicate.get());
      continue;
    }

    ComparisonExpr *comp_expr = static_cast<ComparisonExpr *>(predicate.get());

    // 只有等值连接可以用于哈希
    if (comp_expr->comp() != CompOp::EQUAL_TO) {
      non_equi_predicates_.push_back(predicate.get());
      continue;
    }

    Expression *left_expr  = comp_expr->left().get();
    Expression *right_expr = comp_expr->right().get();

    // 确保两边都是字段表达式
    if (left_expr->type() != ExprType::FIELD || right_expr->type() != ExprType::FIELD) {
      non_equi_predicates_.push_back(predicate.get());
      continue;
    }

    // 将连接键加入列表，暂时不确定哪个来自哪边
    // 在 build_hash_table 中会检测并可能交换
    left_keys.push_back(left_expr);
    right_keys.push_back(right_expr);
  }

  return RC::SUCCESS;
}

RC HashJoinPhysicalOperator::compute_hash(Tuple *tuple, const vector<Expression *> &key_exprs, size_t &hash_value)
{
  hash_value = 0;

  for (Expression *expr : key_exprs) {
    Value value;
    RC    rc = expr->get_value(*tuple, value);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to get value from expression. rc=%s", strrc(rc));
      return rc;
    }

    // 组合多个键的哈希值
    size_t key_hash = value.hash();
    hash_value ^= key_hash + 0x9e3779b9 + (hash_value << 6) + (hash_value >> 2);
  }

  return RC::SUCCESS;
}

RC HashJoinPhysicalOperator::keys_match(Tuple *left_tuple, Tuple *right_tuple, bool &result)
{
  result = true;

  for (size_t i = 0; i < left_join_keys_.size(); i++) {
    // 这里的逻辑需要和 comparisonexpr 中的 get_value 逻辑一致才行
    Value left_value;
    RC    rc = left_join_keys_[i]->get_value(*left_tuple, left_value);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to get left key value. rc=%s", strrc(rc));
      return rc;
    }

    Value right_value;
    rc = right_join_keys_[i]->get_value(*right_tuple, right_value);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to get right key value. rc=%s", strrc(rc));
      return rc;
    }

    if(left_value.is_null() || right_value.is_null()) {
      result = false;
      return RC::SUCCESS;
    }

    // 由于 group by 的需要，null 和 null 的比较目前是返回 0, 但在 join 中应该视为不匹配
    if (left_value.compare(right_value) != 0) {
      result = false;
      return RC::SUCCESS;
    }
  }

  return RC::SUCCESS;
}

RC HashJoinPhysicalOperator::filter_non_equi_conditions(bool &result)
{
  result = true;

  if (non_equi_predicates_.empty()) {
    return RC::SUCCESS;
  }

  // 如果有外部 tuple，需要组合
  Tuple      *eval_tuple = &joined_tuple_;
  JoinedTuple outer_joined_tuple;
  if (outer_tuple_) {
    outer_joined_tuple.set_left(&joined_tuple_);
    outer_joined_tuple.set_right(outer_tuple_);
    eval_tuple = &outer_joined_tuple;
  }

  for (Expression *expr : non_equi_predicates_) {
    Value value;
    RC    rc = expr->get_value(*eval_tuple, value);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to evaluate non-equi predicate. rc=%s", strrc(rc));
      return rc;
    }

    if (!value.get_boolean()) {
      result = false;
      return RC::SUCCESS;
    }
  }

  return RC::SUCCESS;
}