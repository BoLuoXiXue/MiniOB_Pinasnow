#pragma once

#include "sql/expr/expression.h"
#include "storage/tokenizer/tokenizer.h"
#include "storage/tokenizer/jieba_tokenizer.h"
#include "common/lang/sstream.h"

/**
 * @brief TOKENIZE(expr, expr) 函数表达式
 * @ingroup Expression
 * @details 用于执行分词操作, e.g., TOKENIZE('你好世界', 'jieba')
 */
class ExprTokenize : public Expression
{
public:
  ExprTokenize(unique_ptr<Expression> text_expr, unique_ptr<Expression> parser_expr)
      : text_expr_(std::move(text_expr)), parser_expr_(std::move(parser_expr))
  {}
  virtual ~ExprTokenize() = default;

  unique_ptr<Expression> copy() const override
  {
    return make_unique<ExprTokenize>(text_expr_->copy(), parser_expr_->copy());
  }

  bool equal(const Expression &other) const override
  {
    if (this == &other) {
      return true;
    }
    if (type() != other.type()) {
      return false;
    }
    const auto &other_tokenize_expr = static_cast<const ExprTokenize &>(other);
    return text_expr_->equal(*other_tokenize_expr.text_expr_) &&
           parser_expr_->equal(*other_tokenize_expr.parser_expr_);
  }

  ExprType type() const override { return ExprType::TOKENIZE; }
  AttrType value_type() const override { return AttrType::CHARS; }
  int      value_length() const override { return 4096; } // 返回一个较大的默认字符串长度

  RC get_value(const Tuple &tuple, Value &value) const override;
  RC try_get_value(Value &value) const override;

  unique_ptr<Expression> &text_expr() { return text_expr_; }
  unique_ptr<Expression> &parser_expr() { return parser_expr_; }

private:
  RC do_tokenize(const Value &text_val, const Value &parser_val, Value &result) const;

private:
  unique_ptr<Expression> text_expr_;   // 要分词的文本表达式
  unique_ptr<Expression> parser_expr_; // 分词器名称表达式
};