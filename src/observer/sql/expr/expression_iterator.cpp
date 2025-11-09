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
// Created by Wangyunlai on 2024/05/30.
//

#include "sql/expr/expression_iterator.h"
#include "sql/expr/expression.h"
#include "common/log/log.h"
#include "sql/expr/expr_tokenize.h"
#include "sql/expr/expr_match_against.h"

using namespace std;

// 先根据表达式类型从基类转换到相应派生类，再遍历表达式的子表达式，并对每个子表达式调用回调函数
RC ExpressionIterator::iterate_child_expr(Expression &expr, function<RC(unique_ptr<Expression> &)> callback)
{
  RC rc = RC::SUCCESS;

  switch (expr.type()) {
    case ExprType::CAST: {
      auto &cast_expr = static_cast<CastExpr &>(expr);
      rc = callback(cast_expr.child());
    } break;

    case ExprType::COMPARISON: {

      auto &comparison_expr = static_cast<ComparisonExpr &>(expr);
      rc = callback(comparison_expr.left());

      if (OB_SUCC(rc)) {
        rc = callback(comparison_expr.right());
      }

    } break;

    case ExprType::CONJUNCTION: {
      auto &conjunction_expr = static_cast<ConjunctionExpr &>(expr);
      for (auto &child : conjunction_expr.children()) {
        rc = callback(child);
        if (OB_FAIL(rc)) {
          break;
        }
      }
    } break;

    case ExprType::ARITHMETIC: {
      auto &arithmetic_expr = static_cast<ArithmeticExpr &>(expr);
      rc = callback(arithmetic_expr.left());
      if (OB_SUCC(rc)) {
        // 增加右子表达式非空判断，防止空指针异常
        if(arithmetic_expr.right() != nullptr) {
          rc = callback(arithmetic_expr.right());
        }
      }
    } break;

    case ExprType::AGGREGATION: {
      auto &aggregate_expr = static_cast<AggregateExpr &>(expr);
      rc = callback(aggregate_expr.child());
    } break;

    case ExprType::FUNCTION: {
      auto &function_expr = static_cast<FunctionExpr &>(expr);
      if (function_expr.child()) {
        rc = callback(function_expr.child());
        if (OB_FAIL(rc)) {
          break;
        }
      }
      if (function_expr.second_child()) {
        rc = callback(function_expr.second_child());
      }
    } break;

    // --- 处理 TOKENIZE 表达式 ---
    case ExprType::TOKENIZE: {
      auto &tokenize_expr = static_cast<ExprTokenize &>(expr);
      rc = callback(tokenize_expr.text_expr());
      if (OB_SUCC(rc)) {
        rc = callback(tokenize_expr.parser_expr());
      }
    } break;

    // --- 处理 MATCH AGAINST 表达式 ---
    case ExprType::MATCH_AGAINST: {
      auto &match_expr = static_cast<ExprMatchAgainst &>(expr);
      rc = callback(match_expr.column_expr());
      if (OB_SUCC(rc)) {
        rc = callback(match_expr.query_expr());
      }
    } break;

    case ExprType::NONE:
    case ExprType::STAR:
    case ExprType::UNBOUND_FIELD:
    case ExprType::FIELD:
    case ExprType::VALUE: {
      // 这些表达式没有子表达式，不需要处理
      // Do nothing
    } break;

    default: {
      ASSERT(false, "Unknown expression type");
    }
  }

  return rc;
}