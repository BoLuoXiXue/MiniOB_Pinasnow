#pragma once

#include "sql/expr/expression.h"

// "score" 是一个特殊的别名，我们将用它来引用 MATCH...AGAINST 的得分
#define FTS_SCORE_ALIAS_NAME "score"

/**
 * @brief MATCH(col) AGAINST(query) 表达式
 * @ingroup Expression
 * @details 
 * 这个表达式本身不执行搜索。它是一个标记，
 * 1. 在 WHERE 子句中, 它被 PhysicalPlanGenerator 识别，用于触发 FullTextIndexScanOperator。
 * 2. 在 SELECT/ORDER BY 子句中, 它通过 get_value() [cite: 39-65] 从 FullTextScanTuple 中提取预先计算好的分数。
 */
class ExprMatchAgainst : public Expression
{
public:
  ExprMatchAgainst(unique_ptr<Expression> column_expr, unique_ptr<Expression> query_expr)
      : column_expr_(std::move(column_expr)), query_expr_(std::move(query_expr))
  {
      // 别名硬编码为 "score"，以便 SELECT/ORDER BY 可以引用它
      set_alias(FTS_SCORE_ALIAS_NAME);
  }
  virtual ~ExprMatchAgainst() = default;

  unique_ptr<Expression> copy() const override
  {
    return make_unique<ExprMatchAgainst>(column_expr_->copy(), query_expr_->copy());
  }

  bool equal(const Expression &other) const override
  {
    if (type() != other.type()) return false;
    const auto &other_expr = static_cast<const ExprMatchAgainst &>(other);
    return column_expr_->equal(*other_expr.column_expr_) &&
           query_expr_->equal(*other_expr.query_expr_);
  }

  ExprType type() const override { return ExprType::MATCH_AGAINST; }
  // BM25 得分是一个浮点数
  AttrType value_type() const override { return AttrType::FLOATS; }
  int      value_length() const override { return sizeof(float); }

  RC get_value(const Tuple &tuple, Value &value) const override;
  RC try_get_value(Value &value) const override;

  unique_ptr<Expression> &column_expr() { return column_expr_; }
  unique_ptr<Expression> &query_expr() { return query_expr_; }

private:
  unique_ptr<Expression> column_expr_; // 要搜索的列
  unique_ptr<Expression> query_expr_;  // 查询字符串 (e.g., '你好')
};