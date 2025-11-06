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
// Created by Wangyunlai on 2022/12/30.
//

#include "sql/optimizer/predicate_pushdown_rewriter.h"
#include "common/log/log.h"
#include "sql/expr/expression.h"
#include "sql/operator/logical_operator.h"
#include "sql/operator/table_get_logical_operator.h"
#include "sql/operator/view_get_logical_operator.h"

RC PredicatePushdownRewriter::rewrite(unique_ptr<LogicalOperator> &oper, bool &change_made)
{
  RC rc = RC::SUCCESS;
  if (oper->type() != LogicalOperatorType::PREDICATE) {
    return rc;
  }

  if (oper->children().size() != 1) {
    return rc;
  }
  
  // 对 Predicate 下的 TableGet 或 ViewGet 算子进行改写
  unique_ptr<LogicalOperator> &child_oper = oper->children().front();
  if (child_oper->type() != LogicalOperatorType::TABLE_GET && 
      child_oper->type() != LogicalOperatorType::VIEW_GET) {
    return rc;
  }

  vector<unique_ptr<Expression>> &predicate_oper_exprs = oper->expressions();
  if (predicate_oper_exprs.size() != 1) {
    return rc;
  }

  unique_ptr<Expression> &predicate_expr = predicate_oper_exprs.front();
  // 递归判断 predicate_expr 中的表达式，哪些可以下放到 table get 或 view get 算子
  vector<unique_ptr<Expression>> pushdown_exprs;
  rc = get_exprs_can_pushdown(predicate_expr, pushdown_exprs);
  // 注意 or 不进行下推，但不能返回错误
  if (rc != RC::SUCCESS) {
    if(rc != RC::UNIMPLEMENTED){
      LOG_WARN("failed to get exprs can pushdown. rc=%s", strrc(rc));
      return rc;
    }
    rc = RC::SUCCESS;
  }

  if (!predicate_expr || is_empty_predicate(predicate_expr)) {
    // 所有的表达式都下推到了下层算子
    // 这个predicate operator其实就可以不要了。但是这里没办法删除，弄一个空的表达式吧
    LOG_TRACE("all expressions of predicate operator were pushdown to get operator, then make a fake one");

    Value value((bool)true);
    predicate_expr = unique_ptr<Expression>(new ValueExpr(value));
  }

  if (!pushdown_exprs.empty()) {
    change_made = true;
    if (child_oper->type() == LogicalOperatorType::TABLE_GET) {
      auto table_get_oper = static_cast<TableGetLogicalOperator *>(child_oper.get());
      table_get_oper->set_predicates(std::move(pushdown_exprs));
    } else {  // VIEW_GET
      auto view_get_oper = static_cast<ViewGetLogicalOperator *>(child_oper.get());
      view_get_oper->set_predicates(std::move(pushdown_exprs));
    }
  }
  return rc;
}

bool PredicatePushdownRewriter::is_empty_predicate(unique_ptr<Expression> &expr)
{
  bool bool_ret = false;
  if (!expr) {
    return true;
  }

  if (expr->type() == ExprType::CONJUNCTION) {
    ConjunctionExpr *conjunction_expr = static_cast<ConjunctionExpr *>(expr.get());
    if (conjunction_expr->children().empty()) {
      bool_ret = true;
    }
  }

  return bool_ret;
}

/**
 * 查看表达式是否可以直接下放到table get算子的filter
 * @param expr 是当前的表达式。如果可以下放给table get 算子，执行完成后expr就失效了
 * @param pushdown_exprs 当前所有要下放给table get 算子的filter。此函数执行多次，pushdown_exprs 只会增加，不要做清理操作
 */
RC PredicatePushdownRewriter::get_exprs_can_pushdown(
    unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &pushdown_exprs)
{
  RC rc = RC::SUCCESS;
  if (expr->type() == ExprType::CONJUNCTION) {
    ConjunctionExpr *conjunction_expr = static_cast<ConjunctionExpr *>(expr.get());
    // 或 操作的比较，太复杂，现在不考虑
    if (conjunction_expr->conjunction_type() == ConjunctionExpr::Type::OR) {
      LOG_WARN("unsupported or operation");
      rc = RC::UNIMPLEMENTED;
      return rc;
    }

    vector<unique_ptr<Expression>> &child_exprs = conjunction_expr->children();
    for (auto iter = child_exprs.begin(); iter != child_exprs.end();) {
      // 对每个子表达式，判断是否可以下放到table get 算子
      // 如果可以的话，就从当前孩子节点中删除他
      rc = get_exprs_can_pushdown(*iter, pushdown_exprs);
      if (rc != RC::SUCCESS) {
        LOG_WARN("failed to get pushdown expressions. rc=%s", strrc(rc));
        return rc;
      }

      if (!*iter) {
        iter = child_exprs.erase(iter);
      } else {
        ++iter;
      }
    }
  } else if (expr->type() == ExprType::COMPARISON) {
    // 由于这里 Predicate 算子的子算子是 TableGet 算子，而非 Join 算子，也就是查询只是单表，那么经过绑定而判断合法的比较表达式无论如何都可以下推
    // 这里还需要考虑子查询的情况，将子查询表达式留在 Predicate 算子中处理
    ComparisonExpr *cmp_expr = static_cast<ComparisonExpr *>(expr.get());
    // 判断左右表达式中是否就是子查询表达式
    bool has_subquery = false;
    if(cmp_expr->left() && cmp_expr->left()->type() == ExprType::SUBQUERY) {
      has_subquery = true;
    }
    if(cmp_expr->right() && cmp_expr->right()->type() == ExprType::SUBQUERY) {
      has_subquery = true;
    }
    if (!has_subquery) {
      // 可以下推
    pushdown_exprs.emplace_back(std::move(expr));
    }
  }
  return rc;
}
