/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

//
// Created by WangYunlai on 2022/12/30.
//

#include "sql/operator/nested_loop_join_physical_operator.h"

NestedLoopJoinPhysicalOperator::NestedLoopJoinPhysicalOperator() {}

RC NestedLoopJoinPhysicalOperator::open(Trx *trx)
{
  return open(trx, nullptr);
}

RC NestedLoopJoinPhysicalOperator::open(Trx *trx, Tuple *outer_tuple)
{
  if (children_.size() != 2) {
    LOG_WARN("nlj operator should have 2 children");
    return RC::INTERNAL;
  }

  // 保存外部 tuple
  outer_tuple_ = outer_tuple;

  RC rc         = RC::SUCCESS;
  left_         = children_[0].get();
  right_        = children_[1].get();
  right_closed_ = true;
  round_done_   = true;

  rc   = left_->open(trx, outer_tuple);
  trx_ = trx;
  return rc;
}

RC NestedLoopJoinPhysicalOperator::next()
{
  RC rc = RC::SUCCESS;

  // 这里的原实现是错误的，会落入无限循环，之所以没有被发现是因为在 join_physical_operator.h/cpp 中有还有该类的相同实现，除了 next 函数之外其他都相同，NestedLoopJoinPhysicalOperator 的 next 会调用到那里去，而那里没有问题
  // 循环直到找到满足连接条件的记录对
  while (RC::SUCCESS == rc) {
    bool left_need_step = (left_tuple_ == nullptr);

    if (round_done_) {
      left_need_step = true;
    }

    if (left_need_step) {
      rc = left_next();
      if (rc != RC::SUCCESS) {
        return rc;
      }
    }

    rc = right_next();
    if (rc != RC::SUCCESS) {
      if (rc == RC::RECORD_EOF) {
        // 右表遍历完一轮，继续处理左表下一条
        rc = RC::SUCCESS;
        round_done_ = true;
        continue;
      } else {
        return rc;
      }
    }

    // 对当前的 joined tuple 进行过滤
    bool filter_result = false;
    rc                 = filter(filter_result);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to filter joined tuple. rc=%s", strrc(rc));
      return rc;
    }

    if (filter_result) {
      // 通过过滤，返回这条记录
      return RC::SUCCESS;
    }

    // 未通过过滤，继续循环获取下一条
  }

  return rc;
}

RC NestedLoopJoinPhysicalOperator::close()
{
  RC rc = left_->close();
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to close left oper. rc=%s", strrc(rc));
  }

  if (!right_closed_) {
    rc = right_->close();
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to close right oper. rc=%s", strrc(rc));
    } else {
      right_closed_ = true;
    }
  }
  return rc;
}

Tuple *NestedLoopJoinPhysicalOperator::current_tuple() { return &joined_tuple_; }

RC NestedLoopJoinPhysicalOperator::left_next()
{
  RC rc = RC::SUCCESS;
  rc    = left_->next();
  if (rc != RC::SUCCESS) {
    return rc;
  }

  left_tuple_ = left_->current_tuple();
  joined_tuple_.set_left(left_tuple_);
  return rc;
}

RC NestedLoopJoinPhysicalOperator::right_next()
{
  RC rc = RC::SUCCESS;
  if (round_done_) {
    if (!right_closed_) {
      rc = right_->close();

      right_closed_ = true;
      if (rc != RC::SUCCESS) {
        return rc;
      }
    }

    rc = right_->open(trx_);
    if (rc != RC::SUCCESS) {
      return rc;
    }
    right_closed_ = false;

    round_done_ = false;
  }

  rc = right_->next();
  if (rc != RC::SUCCESS) {
    if (rc == RC::RECORD_EOF) {
      round_done_ = true;
    }
    return rc;
  }

  right_tuple_ = right_->current_tuple();
  joined_tuple_.set_right(right_tuple_);
  return rc;
}

RC NestedLoopJoinPhysicalOperator::filter(bool &result)
{
  RC    rc = RC::SUCCESS;
  Value value;

  // 如果没有连接条件，默认通过（笛卡尔积）
  if (predicates_.empty()) {
    result = true;
    return rc;
  }

  // 如果有外部 tuple，需要组合成三元组 (left, right, outer)
  // 可以将 joined_tuple_ 作为左侧，outer_tuple_ 作为右侧，构造新的 JoinedTuple
  Tuple *eval_tuple = &joined_tuple_;
  JoinedTuple outer_joined_tuple;
  if (outer_tuple_) {
    outer_joined_tuple.set_left(&joined_tuple_);
    outer_joined_tuple.set_right(outer_tuple_);
    eval_tuple = &outer_joined_tuple;
  }

  // 对所有连接条件进行 AND 运算
  for (unique_ptr<Expression> &expr : predicates_) {
    rc = expr->get_value(*eval_tuple, value);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to get value from expression. rc=%s", strrc(rc));
      return rc;
    }

    bool tmp_result = value.get_boolean();
    if (!tmp_result) {
      // 任何一个条件不满足，直接返回 false
      result = false;
      return rc;
    }
  }

  // 所有条件都满足
  result = true;
  return rc;
}