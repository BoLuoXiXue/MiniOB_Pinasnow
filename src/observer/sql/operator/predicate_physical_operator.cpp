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
// Created by WangYunlai on 2022/6/27.
//

#include "sql/operator/predicate_physical_operator.h"
#include "common/log/log.h"
#include "sql/stmt/filter_stmt.h"
#include "storage/field/field.h"
#include "storage/record/record.h"

// 前向声明
static void clear_subquery_cache(Expression *expr);

PredicatePhysicalOperator::PredicatePhysicalOperator(std::unique_ptr<Expression> expr) : expression_(std::move(expr))
{
  ASSERT(expression_->value_type() == AttrType::BOOLEANS, "predicate's expression should be BOOLEAN type");
}

RC PredicatePhysicalOperator::open(Trx *trx)
{
  return open(trx, nullptr);
}

RC PredicatePhysicalOperator::open(Trx *trx, Tuple* outer_tuple)
{
  if (children_.size() != 1) {
    LOG_WARN("predicate operator must has one child");
    return RC::INTERNAL;
  }
  outer_tuple_ = outer_tuple;
  return children_[0]->open(trx, outer_tuple);
}

RC PredicatePhysicalOperator::next()
{
  RC                rc   = RC::SUCCESS;
  PhysicalOperator *oper = children_.front().get();

  while (RC::SUCCESS == (rc = oper->next())) {
    Tuple *tuple = oper->current_tuple();
    if (nullptr == tuple) {
      rc = RC::INTERNAL;
      LOG_WARN("failed to get tuple from operator");
      break;
    }

    // JoinedTuple 仅包含左右两个指针，适合在此处使用，用于连接外部tuple和当前tuple，在子查询中传递给表达式计算
    JoinedTuple joined_tuple;
    if(outer_tuple_) {
      joined_tuple.set_left(tuple);
      joined_tuple.set_right(outer_tuple_);
      tuple = &joined_tuple;
    }

    Value value;
    rc = expression_->get_value(*tuple, value);
    if (rc != RC::SUCCESS) {
      return rc;
    }

    if (value.get_boolean()) {
      return rc;
    }
  }
  return rc;
}

RC PredicatePhysicalOperator::close()
{
  // 在关闭时清空所有子查询表达式的缓存
  clear_subquery_cache(expression_.get());
  
  children_[0]->close();
  return RC::SUCCESS;
}

/**
 * @brief 递归清空表达式树中所有子查询表达式的缓存
 * @param expr 要处理的表达式
 */
static void clear_subquery_cache(Expression *expr)
{
  if (nullptr == expr) {
    return;
  }

  switch (expr->type()) {
    case ExprType::SUBQUERY: {
      SubQueryExpr *subquery_expr = static_cast<SubQueryExpr *>(expr);
      subquery_expr->clear_cache();
      break;
    }

    case ExprType::COMPARISON: {
      ComparisonExpr *comp_expr = static_cast<ComparisonExpr *>(expr);
      clear_subquery_cache(comp_expr->left().get());
      clear_subquery_cache(comp_expr->right().get());
      break;
    }

    case ExprType::CONJUNCTION: {
      ConjunctionExpr *conj_expr = static_cast<ConjunctionExpr *>(expr);
      for (const auto &child : conj_expr->children()) {
        clear_subquery_cache(child.get());
      }
      break;
    }

    case ExprType::ARITHMETIC: {
      ArithmeticExpr *arith_expr = static_cast<ArithmeticExpr *>(expr);
      clear_subquery_cache(arith_expr->left().get());
      clear_subquery_cache(arith_expr->right().get());
      break;
    }

    case ExprType::CAST: {
      CastExpr *cast_expr = static_cast<CastExpr *>(expr);
      clear_subquery_cache(cast_expr->child().get());
      break;
    }
    default:
      break;
  }
}

Tuple *PredicatePhysicalOperator::current_tuple() { return children_[0]->current_tuple(); }

RC PredicatePhysicalOperator::tuple_schema(TupleSchema &schema) const
{
  return children_[0]->tuple_schema(schema);
}
