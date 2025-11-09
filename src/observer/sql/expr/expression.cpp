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
// Created by Wangyunlai on 2022/07/05.
//

#include "sql/expr/expression.h"
#include "sql/expr/tuple.h"
#include "sql/expr/arithmetic_operator.hpp"
#include "common/type/vector_type.h"
#include <algorithm>
#include <cctype>
#include <cmath>  // 为 functionexpr 增加此头文件
#include <limits>
#include <vector>
// 为子查询新增头文件
#include "sql/stmt/select_stmt.h"
#include "sql/stmt/filter_stmt.h"
#include "sql/operator/logical_operator.h"
#include "sql/operator/physical_operator.h"
#include "sql/operator/project_physical_operator.h"
#include "sql/operator/project_logical_operator.h"
#include "storage/view/view.h"

using namespace std;

RC FieldExpr::get_value(const Tuple &tuple, Value &value) const
{
  // 注意在 TupleCellSpec 的构造函数中会创建 alias = table_name.field_name
  return tuple.find_cell(TupleCellSpec(table_name(), field_name()), value);
}

bool FieldExpr::equal(const Expression &other) const
{
  if (this == &other) {
    return true;
  }
  if (other.type() != ExprType::FIELD) {
    return false;
  }
  const auto &other_field_expr = static_cast<const FieldExpr &>(other);
  
  // 如果都是视图字段，比较视图和列索引
  if (is_view_field_ && other_field_expr.is_view_field_) {
    return view_ == other_field_expr.view_ && 
           view_column_index_ == other_field_expr.view_column_index_;
  }
  
  // 如果都是表字段，比较表名和字段名
  if (!is_view_field_ && !other_field_expr.is_view_field_) {
    return table_name() == other_field_expr.table_name() && 
           field_name() == other_field_expr.field_name();
  }
  
  // 一个是视图字段，一个是表字段，不相等
  return false;
}

AttrType FieldExpr::value_type() const
{
  if (is_view_field_) {
    // 从视图的 query_expression 中获取类型
    if (view_ != nullptr) {
      const Expression *expr = view_->get_column_expression(view_column_index_);
      if (expr != nullptr) {
        return expr->value_type();
      }
    }
    return AttrType::UNDEFINED;
  }
  return field_.attr_type();
}

int FieldExpr::value_length() const
{
  if (is_view_field_) {
    // 从视图的 query_expression 中获取长度
    if (view_ != nullptr) {
      const Expression *expr = view_->get_column_expression(view_column_index_);
      if (expr != nullptr) {
        return expr->value_length();
      }
    }
    return 0;
  }
  return field_.meta()->len();
}

const char *FieldExpr::table_name() const
{
  // 不管是表还是视图，如果设置了表别名，优先返回别名
  if (!table_alias_.empty()) {
    return table_alias_.c_str();
  }
  
  if (is_view_field_) {
    return view_->name().c_str();
  }
  return field_.table_name();
}

const char *FieldExpr::field_name() const
{
  if (is_view_field_) {
    return view_column_name_.c_str();
  }
  return field_.field_name();
}

// TODO: 在进行表达式计算时，`chunk` 包含了所有列，因此可以通过 `field_id` 获取到对应列。
// 后续可以优化成在 `FieldExpr` 中存储 `chunk` 中某列的位置信息。
RC FieldExpr::get_column(Chunk &chunk, Column &column)
{
  if (pos_ != -1) {
    column.reference(chunk.column(pos_));
  } else {
    column.reference(chunk.column(field().meta()->field_id()));
  }
  return RC::SUCCESS;
}

bool ValueExpr::equal(const Expression &other) const
{
  if (this == &other) {
    return true;
  }
  if (other.type() != ExprType::VALUE) {
    return false;
  }
  const auto &other_value_expr = static_cast<const ValueExpr &>(other);
  return value_.compare(other_value_expr.get_value()) == 0;
}

RC ValueExpr::get_value(const Tuple &tuple, Value &value) const
{
  value = value_;
  return RC::SUCCESS;
}

RC ValueExpr::get_column(Chunk &chunk, Column &column)
{
  column.init(value_, chunk.rows());
  return RC::SUCCESS;
}

/////////////////////////////////////////////////////////////////////////////////
CastExpr::CastExpr(unique_ptr<Expression> child, AttrType cast_type) : child_(std::move(child)), cast_type_(cast_type)
{}

CastExpr::~CastExpr() {}

RC CastExpr::cast(const Value &value, Value &cast_value) const
{
  RC rc = RC::SUCCESS;
  if (this->value_type() == value.attr_type()) {
    cast_value = value;
    return rc;
  }
  rc = Value::cast_to(value, cast_type_, cast_value);
  return rc;
}

RC CastExpr::get_value(const Tuple &tuple, Value &result) const
{
  Value value;
  RC    rc = child_->get_value(tuple, value);
  if (rc != RC::SUCCESS) {
    return rc;
  }

  return cast(value, result);
}

RC CastExpr::get_column(Chunk &chunk, Column &column)
{
  Column child_column;
  RC     rc = child_->get_column(chunk, child_column);
  if (rc != RC::SUCCESS) {
    return rc;
  }
  column.init(cast_type_, child_column.attr_len());
  for (int i = 0; i < child_column.count(); ++i) {
    Value value = child_column.get_value(i);
    Value cast_value;
    rc = cast(value, cast_value);
    if (rc != RC::SUCCESS) {
      return rc;
    }
    column.append_value(cast_value);
  }
  return rc;
}

RC CastExpr::try_get_value(Value &result) const
{
  Value value;
  RC    rc = child_->try_get_value(value);
  if (rc != RC::SUCCESS) {
    return rc;
  }

  return cast(value, result);
}

////////////////////////////////////////////////////////////////////////////////

ComparisonExpr::ComparisonExpr(CompOp comp, unique_ptr<Expression> left, unique_ptr<Expression> right)
    : comp_(comp), left_(std::move(left)), right_(std::move(right))
{}

ComparisonExpr::~ComparisonExpr() {}

RC ComparisonExpr::compare_value(const Value &left, const Value &right, bool &result) const
{
  RC rc = RC::SUCCESS;

  // 处理 IS NULL 和 IS NOT NULL 的情况
  if (comp_ == IS_NULL) {
    // IS NULL: 左边是 NULL 且右边也是 NULL 时返回 true
    if (!right.is_null()) {
      LOG_WARN("IS NULL operator requires NULL value on the right side");
      return RC::INVALID_ARGUMENT;
    }
    result = left.is_null();
    return RC::SUCCESS;
  }

  if (comp_ == IS_NOT_NULL) {
    // IS NOT NULL: 左边非 NULL 且右边是 NULL 时返回 true
    if (!right.is_null()) {
      LOG_WARN("IS NOT NULL operator requires NULL value on the right side");
      return RC::INVALID_ARGUMENT;
    }
    result = !left.is_null();
    return RC::SUCCESS;
  }

  // 对于其他比较运算符(=, <, >, <=, >=, <>)
  // 只要有一个操作数是 NULL，结果就是 false
  if (left.is_null() || right.is_null()) {
    result = false;
    return RC::SUCCESS;
  }

  int cmp_result = left.compare(right);

  // 如果 compare 返回 INT32_MAX，表示无法比较，若代码没有错误不可能出现这种情况，所以直接 assert
  if (cmp_result == INT32_MAX) {
    ASSERT(false, "failed to compare values");
  }

  result = false;
  switch (comp_) {
    case EQUAL_TO: {
      result = (0 == cmp_result);
    } break;
    case LESS_EQUAL: {
      result = (cmp_result <= 0);
    } break;
    case NOT_EQUAL: {
      result = (cmp_result != 0);
    } break;
    case LESS_THAN: {
      result = (cmp_result < 0);
    } break;
    case GREAT_EQUAL: {
      result = (cmp_result >= 0);
    } break;
    case GREAT_THAN: {
      result = (cmp_result > 0);
    } break;
    default: {
      LOG_WARN("unsupported comparison. %d", comp_);
      rc = RC::INTERNAL;
    } break;
  }

  return rc;
}

// 在比较表达式简化规则中调用，若返回 SUCCESS 意味着该表达式可以使用确定的 true 或 false 值代替
RC ComparisonExpr::try_get_value(Value &cell) const
{
  if(left_ == nullptr || right_ == nullptr) {
    LOG_WARN("left or right expression is null");
    return RC::INVALID_ARGUMENT;
  }
  
  // 检查左表达式
  if (left_->type() == ExprType::VALUE) {
    ValueExpr *left_value_expr = static_cast<ValueExpr *>(left_.get());
    const Value &left_cell = left_value_expr->get_value();
    
    // 如果左值是 NULL，并且比较运算符不是 IS_NULL 和 IS_NOT_NULL ，而是普通的比较运算符，直接返回 false
    if (left_cell.is_null() && comp_ != IS_NULL && comp_ != IS_NOT_NULL) {
      cell.set_boolean(false);
      return RC::SUCCESS;
    }
  }
  
  // 检查右表达式
  if (right_->type() == ExprType::VALUE) {
    ValueExpr *right_value_expr = static_cast<ValueExpr *>(right_.get());
    const Value &right_cell = right_value_expr->get_value();
    
    // 如果右值是 NULL，直接返回 false
    if (right_cell.is_null() && comp_ != IS_NULL && comp_ != IS_NOT_NULL) {
      cell.set_boolean(false);
      return RC::SUCCESS;
    }
  }
  
  // 如果两个表达式都是 VALUE 且都不是 NULL，走原逻辑
  if (left_->type() == ExprType::VALUE && right_->type() == ExprType::VALUE) {
    ValueExpr   *left_value_expr  = static_cast<ValueExpr *>(left_.get());
    ValueExpr   *right_value_expr = static_cast<ValueExpr *>(right_.get());
    const Value &left_cell        = left_value_expr->get_value();
    const Value &right_cell       = right_value_expr->get_value();

    bool value = false;
    RC   rc    = compare_value(left_cell, right_cell, value);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to compare tuple cells. rc=%s", strrc(rc));
    } else {
      cell.set_boolean(value);
    }
    return rc;
  }

  return RC::INVALID_ARGUMENT;
}

RC ComparisonExpr::get_value(const Tuple &tuple, Value &value) const
{
  RC rc = RC::SUCCESS;

  // 处理 EXISTS/NOT EXISTS
  if (comp_ == EXISTS_OP || comp_ == NOT_EXISTS_OP) {
    if (right_->type() != ExprType::SUBQUERY) {
      LOG_WARN("EXISTS/NOT EXISTS requires subquery on the right");
      return RC::INTERNAL;
    }

    SubQueryExpr *subquery_expr = static_cast<SubQueryExpr *>(right_.get());
    bool          exists        = false;
    rc                          = subquery_expr->check_exists(tuple, exists);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to check exists in subquery. rc=%s", strrc(rc));
      return rc;
    }

    // NOT EXISTS 取反
    if (comp_ == NOT_EXISTS_OP) {
      exists = !exists;
    }

    value.set_boolean(exists);
    return RC::SUCCESS;
  }

  // 处理 IN/NOT IN
  if (comp_ == IN_OP || comp_ == NOT_IN_OP) {
    Value left_value;
    rc = left_->get_value(tuple, left_value);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to get value of left expression. rc=%s", strrc(rc));
      return rc;
    }

    bool found         = false;
    bool is_null_found = false;

    // 右侧可以是子查询或值列表
    if (right_->type() == ExprType::SUBQUERY) {
      SubQueryExpr              *subquery_expr = static_cast<SubQueryExpr *>(right_.get());
      unique_ptr<ValueListTuple> result_tuple;
      rc = subquery_expr->get_tuple(tuple, result_tuple);
      if (rc != RC::SUCCESS) {
        return rc;
      }

      // 检查左值是否在子查询结果中
      int cell_count = result_tuple->cell_num();

      for (int i = 0; i < cell_count; ++i) {
        Value cell;
        rc = result_tuple->cell_at(i, cell);
        if (rc != RC::SUCCESS) {
          return rc;
        }

        // NOT IN 情况遇到 NULL 值直接返回 false
        if (cell.is_null() && comp_ == NOT_IN_OP) {
          is_null_found = true;
          break;
        }

        // 比较值
        if (left_value.compare(cell) == 0) {
          found = true;
          break;
        }
      }
    } else if (right_->type() == ExprType::VALUE_LIST) {
      // 处理值列表
      ValueListExpr *value_list_expr = static_cast<ValueListExpr *>(right_.get());
      const vector<Value> &values = value_list_expr->get_values();

      for (const Value &val : values) {
        // NOT IN 情况遇到 NULL 值
        if (val.is_null() && comp_ == NOT_IN_OP) {
          is_null_found = true;
          break;
        }

        // 比较值
        if (left_value.compare(val) == 0) {
          found = true;
          break;
        }
      }
    } else {
      LOG_WARN("IN/NOT IN requires subquery or value list on the right");
      return RC::INTERNAL;
    }

    // 处理 NOT IN 的结果
    if (comp_ == NOT_IN_OP) {
      // 如果子查询或值列表中有 NULL 值，结果为 false
      if (is_null_found) {
        value.set_boolean(false);
        return RC::SUCCESS;
      }
      // 否则取反
      found = !found;
    }

    value.set_boolean(found);
    return RC::SUCCESS;
  }

  // 处理标量子查询比较
  Value left_value;
  Value right_value;

  rc = left_->get_value(tuple, left_value);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get value of left expression. rc=%s", strrc(rc));
    return rc;
  }
  rc = right_->get_value(tuple, right_value);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get value of right expression. rc=%s", strrc(rc));
    return rc;
  }

  bool bool_value = false;

  rc = compare_value(left_value, right_value, bool_value);
  if (rc == RC::SUCCESS) {
    value.set_boolean(bool_value);
  }
  return rc;
}

RC ComparisonExpr::eval(Chunk &chunk, vector<uint8_t> &select)
{
  RC     rc = RC::SUCCESS;
  Column left_column;
  Column right_column;

  rc = left_->get_column(chunk, left_column);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get value of left expression. rc=%s", strrc(rc));
    return rc;
  }
  rc = right_->get_column(chunk, right_column);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get value of right expression. rc=%s", strrc(rc));
    return rc;
  }
  if (left_column.attr_type() != right_column.attr_type()) {
    LOG_WARN("cannot compare columns with different types");
    return RC::INTERNAL;
  }
  if (left_column.attr_type() == AttrType::INTS) {
    rc = compare_column<int>(left_column, right_column, select);
  } else if (left_column.attr_type() == AttrType::FLOATS) {
    rc = compare_column<float>(left_column, right_column, select);
  } else if (is_string_type(left_column.attr_type())) {
    int rows = 0;
    if (left_column.column_type() == Column::Type::CONSTANT_COLUMN) {
      rows = right_column.count();
    } else {
      rows = left_column.count();
    }
    for (int i = 0; i < rows; ++i) {
      Value left_val  = left_column.get_value(i);
      Value right_val = right_column.get_value(i);
      bool  result    = false;
      rc              = compare_value(left_val, right_val, result);
      if (rc != RC::SUCCESS) {
        LOG_WARN("failed to compare tuple cells. rc=%s", strrc(rc));
        return rc;
      }
      select[i] &= result ? 1 : 0;
    }

  } else {
    LOG_WARN("unsupported data type %d", left_column.attr_type());
    return RC::INTERNAL;
  }
  return rc;
}

template <typename T>
RC ComparisonExpr::compare_column(const Column &left, const Column &right, vector<uint8_t> &result) const
{
  RC rc = RC::SUCCESS;

  bool left_const  = left.column_type() == Column::Type::CONSTANT_COLUMN;
  bool right_const = right.column_type() == Column::Type::CONSTANT_COLUMN;
  if (left_const && right_const) {
    compare_result<T, true, true>((T *)left.data(), (T *)right.data(), left.count(), result, comp_);
  } else if (left_const && !right_const) {
    compare_result<T, true, false>((T *)left.data(), (T *)right.data(), right.count(), result, comp_);
  } else if (!left_const && right_const) {
    compare_result<T, false, true>((T *)left.data(), (T *)right.data(), left.count(), result, comp_);
  } else {
    compare_result<T, false, false>((T *)left.data(), (T *)right.data(), left.count(), result, comp_);
  }
  return rc;
}

////////////////////////////////////////////////////////////////////////////////
ConjunctionExpr::ConjunctionExpr(Type type, vector<unique_ptr<Expression>> &children)
    : conjunction_type_(type), children_(std::move(children))
{}

RC ConjunctionExpr::get_value(const Tuple &tuple, Value &value) const
{
  RC rc = RC::SUCCESS;
  if (children_.empty()) {
    value.set_boolean(true);
    return rc;
  }

  Value tmp_value;
  for (const unique_ptr<Expression> &expr : children_) {
    rc = expr->get_value(tuple, tmp_value);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to get value by child expression. rc=%s", strrc(rc));
      return rc;
    }
    bool bool_value = tmp_value.get_boolean();
    // 短路求值
    if ((conjunction_type_ == Type::AND && !bool_value) || (conjunction_type_ == Type::OR && bool_value)) {
      value.set_boolean(bool_value);
      return rc;
    }
  }
  // 如果跳出循环而没有返回，说明对于 AND 来说所有子表达式都为 true，对于 OR 来说所有子表达式都为 false，那么
  // default_value 就是结果
  bool default_value = (conjunction_type_ == Type::AND);
  value.set_boolean(default_value);
  return rc;
}

////////////////////////////////////////////////////////////////////////////////

ArithmeticExpr::ArithmeticExpr(ArithmeticExpr::Type type, Expression *left, Expression *right)
    : arithmetic_type_(type), left_(left), right_(right)
{}
ArithmeticExpr::ArithmeticExpr(ArithmeticExpr::Type type, unique_ptr<Expression> left, unique_ptr<Expression> right)
    : arithmetic_type_(type), left_(std::move(left)), right_(std::move(right))
{}

bool ArithmeticExpr::equal(const Expression &other) const
{
  if (this == &other) {
    return true;
  }
  if (type() != other.type()) {
    return false;
  }
  auto &other_arith_expr = static_cast<const ArithmeticExpr &>(other);
  return arithmetic_type_ == other_arith_expr.arithmetic_type() && left_->equal(*other_arith_expr.left_) &&
         right_->equal(*other_arith_expr.right_);
}

// value_type 函数用于返回或静态推断表达式的结果
AttrType ArithmeticExpr::value_type() const
{
  if (!right_) {
    return left_->value_type();
  }

  if ((left_->value_type() == AttrType::INTS) &&
   (right_->value_type() == AttrType::INTS) &&
      arithmetic_type_ != Type::DIV) {
    return AttrType::INTS;
  }

  // 其他情况一律返回浮点型，包括除法，以及有浮点、字符串、日期类型参与的运算
  return AttrType::FLOATS;
}

RC ArithmeticExpr::calc_value(const Value &left_value, const Value &right_value, Value &value) const
{
  RC rc = RC::SUCCESS;

  // target_type 在左右表达式有一个表达式结果为 NULL 类型时就会被设置成 NULL 类型，进而把运算引向 NULL 类型中，最终实现
  // NULL 类型在计算中的传播
  AttrType target_type;
  if (left_value.is_null() || right_value.is_null()) {
    target_type = AttrType::NULLS;
  }
  else{
    target_type = value_type();
  }
  value.set_type(target_type);

  switch (arithmetic_type_) {
    case Type::ADD: {
      Value::add(left_value, right_value, value);
    } break;

    case Type::SUB: {
      Value::subtract(left_value, right_value, value);
    } break;

    case Type::MUL: {
      Value::multiply(left_value, right_value, value);
    } break;

    case Type::DIV: {
      Value::divide(left_value, right_value, value);
    } break;

    case Type::NEGATIVE: {
      Value::negative(left_value, value);
    } break;

    default: {
      rc = RC::INTERNAL;
      LOG_WARN("unsupported arithmetic type. %d", arithmetic_type_);
    } break;
  }
  return rc;
}

template <bool LEFT_CONSTANT, bool RIGHT_CONSTANT>
RC ArithmeticExpr::execute_calc(
    const Column &left, const Column &right, Column &result, Type type, AttrType attr_type) const
{
  RC rc = RC::SUCCESS;
  switch (type) {
    case Type::ADD: {
      if (attr_type == AttrType::INTS) {
        binary_operator<LEFT_CONSTANT, RIGHT_CONSTANT, int, AddOperator>(
            (int *)left.data(), (int *)right.data(), (int *)result.data(), result.capacity());
      } else if (attr_type == AttrType::FLOATS) {
        binary_operator<LEFT_CONSTANT, RIGHT_CONSTANT, float, AddOperator>(
            (float *)left.data(), (float *)right.data(), (float *)result.data(), result.capacity());
      } else {
        rc = RC::UNIMPLEMENTED;
      }
    } break;
    case Type::SUB:
      if (attr_type == AttrType::INTS) {
        binary_operator<LEFT_CONSTANT, RIGHT_CONSTANT, int, SubtractOperator>(
            (int *)left.data(), (int *)right.data(), (int *)result.data(), result.capacity());
      } else if (attr_type == AttrType::FLOATS) {
        binary_operator<LEFT_CONSTANT, RIGHT_CONSTANT, float, SubtractOperator>(
            (float *)left.data(), (float *)right.data(), (float *)result.data(), result.capacity());
      } else {
        rc = RC::UNIMPLEMENTED;
      }
      break;
    case Type::MUL:
      if (attr_type == AttrType::INTS) {
        binary_operator<LEFT_CONSTANT, RIGHT_CONSTANT, int, MultiplyOperator>(
            (int *)left.data(), (int *)right.data(), (int *)result.data(), result.capacity());
      } else if (attr_type == AttrType::FLOATS) {
        binary_operator<LEFT_CONSTANT, RIGHT_CONSTANT, float, MultiplyOperator>(
            (float *)left.data(), (float *)right.data(), (float *)result.data(), result.capacity());
      } else {
        rc = RC::UNIMPLEMENTED;
      }
      break;
    case Type::DIV:
      if (attr_type == AttrType::INTS) {
        binary_operator<LEFT_CONSTANT, RIGHT_CONSTANT, int, DivideOperator>(
            (int *)left.data(), (int *)right.data(), (int *)result.data(), result.capacity());
      } else if (attr_type == AttrType::FLOATS) {
        binary_operator<LEFT_CONSTANT, RIGHT_CONSTANT, float, DivideOperator>(
            (float *)left.data(), (float *)right.data(), (float *)result.data(), result.capacity());
      } else {
        rc = RC::UNIMPLEMENTED;
      }
      break;
    case Type::NEGATIVE:
      if (attr_type == AttrType::INTS) {
        unary_operator<LEFT_CONSTANT, int, NegateOperator>((int *)left.data(), (int *)result.data(), result.capacity());
      } else if (attr_type == AttrType::FLOATS) {
        unary_operator<LEFT_CONSTANT, float, NegateOperator>(
            (float *)left.data(), (float *)result.data(), result.capacity());
      } else {
        rc = RC::UNIMPLEMENTED;
      }
      break;
    default: rc = RC::UNIMPLEMENTED; break;
  }
  if (rc == RC::SUCCESS) {
    result.set_count(result.capacity());
  }
  return rc;
}

RC ArithmeticExpr::get_value(const Tuple &tuple, Value &value) const
{
  RC rc = RC::SUCCESS;

  Value left_value;
  Value right_value;

  rc = left_->get_value(tuple, left_value);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get value of left expression. rc=%s", strrc(rc));
    return rc;
  }

  // 注意：单目运算符没有 right_，例如负号运算，此时 right_value 保持默认值，不能调用 right_->get_value 引发空指针异常
  if (!right_) {
    return calc_value(left_value, Value(), value);
  }

  rc = right_->get_value(tuple, right_value);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get value of right expression. rc=%s", strrc(rc));
    return rc;
  }
  return calc_value(left_value, right_value, value);
}

RC ArithmeticExpr::get_column(Chunk &chunk, Column &column)
{
  RC rc = RC::SUCCESS;
  if (pos_ != -1) {
    column.reference(chunk.column(pos_));
    return rc;
  }
  Column left_column;
  Column right_column;

  rc = left_->get_column(chunk, left_column);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get column of left expression. rc=%s", strrc(rc));
    return rc;
  }
  rc = right_->get_column(chunk, right_column);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get column of right expression. rc=%s", strrc(rc));
    return rc;
  }
  return calc_column(left_column, right_column, column);
}

RC ArithmeticExpr::calc_column(const Column &left_column, const Column &right_column, Column &column) const
{
  RC rc = RC::SUCCESS;

  const AttrType target_type = value_type();
  column.init(target_type, left_column.attr_len(), max(left_column.count(), right_column.count()));
  bool left_const  = left_column.column_type() == Column::Type::CONSTANT_COLUMN;
  bool right_const = right_column.column_type() == Column::Type::CONSTANT_COLUMN;
  if (left_const && right_const) {
    column.set_column_type(Column::Type::CONSTANT_COLUMN);
    rc = execute_calc<true, true>(left_column, right_column, column, arithmetic_type_, target_type);
  } else if (left_const && !right_const) {
    column.set_column_type(Column::Type::NORMAL_COLUMN);
    rc = execute_calc<true, false>(left_column, right_column, column, arithmetic_type_, target_type);
  } else if (!left_const && right_const) {
    column.set_column_type(Column::Type::NORMAL_COLUMN);
    rc = execute_calc<false, true>(left_column, right_column, column, arithmetic_type_, target_type);
  } else {
    column.set_column_type(Column::Type::NORMAL_COLUMN);
    rc = execute_calc<false, false>(left_column, right_column, column, arithmetic_type_, target_type);
  }
  return rc;
}

RC ArithmeticExpr::try_get_value(Value &value) const
{
  RC rc = RC::SUCCESS;

  Value left_value;
  Value right_value;

  rc = left_->try_get_value(left_value);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get value of left expression. rc=%s", strrc(rc));
    return rc;
  }

  if (right_) {
    rc = right_->try_get_value(right_value);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to get value of right expression. rc=%s", strrc(rc));
      return rc;
    }
  }

  return calc_value(left_value, right_value, value);
}

////////////////////////////////////////////////////////////////////////////////

UnboundAggregateExpr::UnboundAggregateExpr(const char *aggregate_name, Expression *child)
    : aggregate_name_(aggregate_name), child_(child)
{}

UnboundAggregateExpr::UnboundAggregateExpr(const char *aggregate_name, unique_ptr<Expression> child)
    : aggregate_name_(aggregate_name), child_(std::move(child))
{}

////////////////////////////////////////////////////////////////////////////////
AggregateExpr::AggregateExpr(Type type, Expression *child) : aggregate_type_(type), child_(child) {}

AggregateExpr::AggregateExpr(Type type, unique_ptr<Expression> child) : aggregate_type_(type), child_(std::move(child))
{}

RC AggregateExpr::get_column(Chunk &chunk, Column &column)
{
  RC rc = RC::SUCCESS;
  if (pos_ != -1) {
    column.reference(chunk.column(pos_));
  } else {
    rc = RC::INTERNAL;
  }
  return rc;
}

bool AggregateExpr::equal(const Expression &other) const
{
  if (this == &other) {
    return true;
  }
  if (other.type() != type()) {
    return false;
  }
  const AggregateExpr &other_aggr_expr = static_cast<const AggregateExpr &>(other);
  return aggregate_type_ == other_aggr_expr.aggregate_type() && child_->equal(*other_aggr_expr.child());
}

unique_ptr<Aggregator> AggregateExpr::create_aggregator() const
{
  unique_ptr<Aggregator> aggregator;
  switch (aggregate_type_) {
    case Type::SUM: {
      aggregator = make_unique<SumAggregator>();
      break;
    }
    case Type::COUNT: {
      aggregator = make_unique<CountAggregator>();
      break;
    }
    case Type::AVG: {
      aggregator = make_unique<AvgAggregator>();
      break;
    }
    case Type::MAX: {
      aggregator = make_unique<MaxAggregator>();
      break;
    }
    case Type::MIN: {
      aggregator = make_unique<MinAggregator>();
      break;
    }
    default: {
      ASSERT(false, "unsupported aggregate type");
      break;
    }
  }
  return aggregator;
}

RC AggregateExpr::get_value(const Tuple &tuple, Value &value) const
{
  // 不使用 group by 逻辑算子创建时的 pos 机制，而是直接匹配 TupleCellSpec 从 Tuple 中获取值
  return tuple.find_cell(TupleCellSpec(name()), value);
}

RC AggregateExpr::type_from_string(const char *type_str, AggregateExpr::Type &type)
{
  RC rc = RC::SUCCESS;
  if (0 == strcasecmp(type_str, "count")) {
    type = Type::COUNT;
  } else if (0 == strcasecmp(type_str, "sum")) {
    type = Type::SUM;
  } else if (0 == strcasecmp(type_str, "avg")) {
    type = Type::AVG;
  } else if (0 == strcasecmp(type_str, "max")) {
    type = Type::MAX;
  } else if (0 == strcasecmp(type_str, "min")) {
    type = Type::MIN;
  } else {
    rc = RC::INVALID_ARGUMENT;
  }
  return rc;
}
////////////////////////////////////////////////////////////////////////////////
// FunctionExpr Implementation

FunctionExpr::FunctionExpr(Type type, Expression *child, Value additional_param)
    : FunctionExpr(type, child, nullptr, additional_param)
{}

FunctionExpr::FunctionExpr(Type type, unique_ptr<Expression> child, Value additional_param)
    : FunctionExpr(type, std::move(child), nullptr, additional_param)
{}

FunctionExpr::FunctionExpr(Type type, Expression *first_child, Expression *second_child, Value additional_param)
    : func_type_(type), child_(first_child), second_child_(second_child), additional_param_(additional_param)
{}

FunctionExpr::FunctionExpr(Type type,
                           unique_ptr<Expression> first_child,
                           unique_ptr<Expression> second_child,
                           Value additional_param)
    : func_type_(type),
      child_(std::move(first_child)),
      second_child_(std::move(second_child)),
      additional_param_(additional_param)
{}

bool FunctionExpr::equal(const Expression &other) const
{
  if (this == &other) {
    return true;
  }
  if (type() != other.type()) {
    return false;
  }
  const auto &other_func_expr = static_cast<const FunctionExpr &>(other);

  bool first_child_equal = true;
  if (child_ || other_func_expr.child_) {
    if (child_ && other_func_expr.child_) {
      first_child_equal = child_->equal(*other_func_expr.child_);
    } else {
      first_child_equal = false;
    }
  }

  bool second_child_equal = true;
  if (second_child_ || other_func_expr.second_child_) {
    if (second_child_ && other_func_expr.second_child_) {
      second_child_equal = second_child_->equal(*other_func_expr.second_child_);
    } else {
      second_child_equal = false;
    }
  }

  bool additional_equal = additional_param_.attr_type() == other_func_expr.additional_param_.attr_type();
  if (additional_equal && additional_param_.attr_type() != AttrType::UNDEFINED) {
    additional_equal = additional_param_.compare(other_func_expr.additional_param_) == 0;
  }

  return func_type_ == other_func_expr.func_type_ && first_child_equal && second_child_equal && additional_equal;
}

AttrType FunctionExpr::value_type() const
{
  switch (func_type_) {
    case Type::LENGTH: return AttrType::INTS;
    case Type::ROUND: return AttrType::FLOATS;
    case Type::DATE_FORMAT: return AttrType::CHARS;
    case Type::STRING_TO_VECTOR: return AttrType::VECTORS;
    case Type::VECTOR_TO_STRING: return AttrType::CHARS;
    case Type::DISTANCE:
    case Type::COSINE_DISTANCE:
    case Type::EUCLIDEAN_DISTANCE:
    case Type::DOT_PRODUCT: return AttrType::FLOATS;
    default: return AttrType::UNDEFINED;
  }
}

int FunctionExpr::value_length() const
{
  switch (func_type_) {
    case Type::LENGTH: return sizeof(int);
    case Type::ROUND: return sizeof(float);
    // 暂时设 DATE_FORMAT 返回的字符串最大长度为 255
    case Type::DATE_FORMAT: return 255;  // 字符串类型，返回最大长度
    case Type::STRING_TO_VECTOR: return 2048;
    case Type::VECTOR_TO_STRING: return 262128;
    case Type::DISTANCE:
    case Type::COSINE_DISTANCE:
    case Type::EUCLIDEAN_DISTANCE:
    case Type::DOT_PRODUCT: return sizeof(float);
    default: return 4;
  }
}

RC FunctionExpr::get_value(const Tuple &tuple, Value &value) const
{
  if (child_ == nullptr) {
    return RC::INVALID_ARGUMENT;
  }

  Value child_value;
  RC    rc = child_->get_value(tuple, child_value);
  if (rc != RC::SUCCESS) {
    return rc;
  }

  // 处理 NULL 值
  if (child_value.is_null()) {
    value.set_null();
    return RC::SUCCESS;
  }

  Value second_value;
  const bool need_second_child = func_type_ == Type::DISTANCE || func_type_ == Type::COSINE_DISTANCE ||
                                 func_type_ == Type::EUCLIDEAN_DISTANCE || func_type_ == Type::DOT_PRODUCT;
  if (need_second_child) {
    if (!second_child_) {
      LOG_WARN("function expects two arguments but second child is null");
      return RC::INVALID_ARGUMENT;
    }
    rc = second_child_->get_value(tuple, second_value);
    if (rc != RC::SUCCESS) {
      return rc;
    }
    if (second_value.is_null()) {
      value.set_null();
      return RC::SUCCESS;
    }
  }

  switch (func_type_) {
    case Type::LENGTH: return calc_length(child_value, value);
    case Type::ROUND: return calc_round(child_value, value);
    case Type::DATE_FORMAT: return calc_date_format(child_value, value);
    case Type::STRING_TO_VECTOR: return calc_string_to_vector(child_value, value);
    case Type::VECTOR_TO_STRING: return calc_vector_to_string(child_value, value);
    case Type::DISTANCE:
    case Type::COSINE_DISTANCE:
    case Type::EUCLIDEAN_DISTANCE:
    case Type::DOT_PRODUCT: return calc_distance(child_value, second_value, value);
    default: return RC::UNIMPLEMENTED;
  }
}

// 暂时不管 column 版本的实现
// RC FunctionExpr::get_column(Chunk &chunk, Column &column)
// {
//   if (pos_ != -1) {
//     column.reference(chunk.column(pos_));
//     return RC::SUCCESS;
//   }

//   Column child_column;
//   RC     rc = child_->get_column(chunk, child_column);
//   if (rc != RC::SUCCESS) {
//     return rc;
//   }

//   column.init(value_type(), value_length(), child_column.count());

//   for (int i = 0; i < child_column.count(); ++i) {
//     Value child_value = child_column.get_value(i);
//     Value result_value;

//     // 处理 NULL 值
//     if (child_value.is_null()) {
//       result_value.set_null();
//       column.append_value(result_value);
//       continue;
//     }

//     switch (func_type_) {
//       case Type::LENGTH: rc = calc_length(child_value, result_value); break;
//       case Type::ROUND: rc = calc_round(child_value, result_value); break;
//       case Type::DATE_FORMAT: rc = calc_date_format(child_value, result_value); break;
//       default: rc = RC::UNIMPLEMENTED; break;
//     }

//     if (rc != RC::SUCCESS) {
//       return rc;
//     }

//     column.append_value(result_value);
//   }

//   return RC::SUCCESS;
// }

RC FunctionExpr::try_get_value(Value &value) const
{
  if (child_ == nullptr) {
    return RC::INVALID_ARGUMENT;
  }

  Value child_value;
  RC    rc = child_->try_get_value(child_value);
  if (rc != RC::SUCCESS) {
    return rc;
  }

  // 处理 NULL 值
  if (child_value.is_null()) {
    value.set_null();
    return RC::SUCCESS;
  }

  Value second_value;
  const bool need_second_child = func_type_ == Type::DISTANCE || func_type_ == Type::COSINE_DISTANCE ||
                                 func_type_ == Type::EUCLIDEAN_DISTANCE || func_type_ == Type::DOT_PRODUCT;
  if (need_second_child) {
    if (!second_child_) {
      LOG_WARN("function expects two arguments but second child is null");
      return RC::INVALID_ARGUMENT;
    }
    rc = second_child_->try_get_value(second_value);
    if (rc != RC::SUCCESS) {
      return rc;
    }
    if (second_value.is_null()) {
      value.set_null();
      return RC::SUCCESS;
    }
  }

  switch (func_type_) {
    case Type::LENGTH: return calc_length(child_value, value);
    case Type::ROUND: return calc_round(child_value, value);
    case Type::DATE_FORMAT: return calc_date_format(child_value, value);
    case Type::STRING_TO_VECTOR: return calc_string_to_vector(child_value, value);
    case Type::VECTOR_TO_STRING: return calc_vector_to_string(child_value, value);
    case Type::DISTANCE:
    case Type::COSINE_DISTANCE:
    case Type::EUCLIDEAN_DISTANCE:
    case Type::DOT_PRODUCT: return calc_distance(child_value, second_value, value);
    default: return RC::UNIMPLEMENTED;
  }
}

RC FunctionExpr::calc_length(const Value &input, Value &result) const
{
  // 题目要求输入必须是字符串类型，否则返回错误
  if (input.attr_type() != AttrType::CHARS) {
    LOG_WARN("LENGTH function requires a string input");
    return RC::INVALID_ARGUMENT;
  }
  // 转换为字符串并计算长度
  string str_value = input.to_string();
  result.set_int(static_cast<int>(str_value.length()));
  return RC::SUCCESS;
}

RC FunctionExpr::calc_round(const Value &input, Value &result) const
{
  // 题目要求输入必须是浮点类型，否则返回错误
  if (input.attr_type() != AttrType::FLOATS) {
    LOG_WARN("ROUND function requires a float input");
    return RC::INVALID_ARGUMENT;
  }

  float value = input.get_float();

  // 检查是否有第二个参数（小数位数）
  int decimal_places = 0;
  if (additional_param_.attr_type() != AttrType::UNDEFINED) {
    // 检查额外参数是否符合要求
    if (additional_param_.attr_type() != AttrType::INTS) {
      LOG_WARN("ROUND function requires an integer as the second argument for decimal places");
      return RC::INVALID_ARGUMENT;
    }
    decimal_places = additional_param_.get_int();
  }

  // 银行家舍入法（四舍六入五成双）
  // 将小数点向右移动 decimal_places（若为负数，则向左移动）位，保证小数点在所要求的舍入位置末尾，对该整数进行四舍五入后再将小数点移回
  float multiplier = std::pow(10.0f, decimal_places);
  float scaled     = value * multiplier;

  // 获取整数部分和小数部分
  float int_part;
  float frac_part = std::modf(scaled, &int_part);

  // 处理负数情况
  float abs_frac = std::fabs(frac_part);

  float rounded;
  if (abs_frac < 0.5f - 1e-9f) {
    // 小于 0.5，舍去
    rounded = int_part;
  } else if (abs_frac > 0.5f + 1e-9f) {
    // 大于 0.5，进位
    rounded = int_part + (frac_part > 0 ? 1.0f : -1.0f);
  } else {
    // 等于 0.5，采用奇进偶舍（五成双）
    int int_value = static_cast<int>(int_part);
    if (int_value % 2 == 0) {
      // 偶数，舍去
      rounded = int_part;
    } else {
      // 奇数，进位
      rounded = int_part + (frac_part > 0 ? 1.0f : -1.0f);
    }
  }

  result.set_float(rounded / multiplier);
  return RC::SUCCESS;
}

RC FunctionExpr::calc_date_format(const Value &input, Value &result) const
{
  // 题目要求输入必须是日期字符串类型，否则返回错误
  // 尝试将 input 转换成 date 类型，以验证其为日期字符串
  Value date_value;
  RC    rc = input.cast_to(input, AttrType::DATES, date_value);
  if (rc != RC::SUCCESS) {
    LOG_WARN("DATE_FORMAT function requires a date string input");
    return rc;
  }

  // 从 date 类型 value 中获取日期字符串
  string date_str = date_value.to_string();

  // 获取格式字符串
  string format_str;
  if (additional_param_.attr_type() == AttrType::CHARS) {
    format_str = additional_param_.get_string();
  } else {
    LOG_WARN("DATE_FORMAT requires a format string");
    return RC::INVALID_ARGUMENT;
  }

  string formatted = format_date_string(date_str, format_str);
  result.set_string(formatted.c_str());

  return RC::SUCCESS;
}

RC FunctionExpr::calc_string_to_vector(const Value &input, Value &result) const
{
  if (input.attr_type() != AttrType::CHARS) {
    LOG_WARN("STRING_TO_VECTOR requires a string input");
    return RC::INVALID_ARGUMENT;
  }

  VectorType    vector_type;
  vector<float> vec;
  RC            rc = vector_type.parse_vector_from_string(input.get_string(), vec);
  if (rc != RC::SUCCESS) {
    return rc;
  }

  result.set_vector(vec);
  return RC::SUCCESS;
}

RC FunctionExpr::calc_vector_to_string(const Value &input, Value &result) const
{
  if (input.attr_type() != AttrType::VECTORS) {
    LOG_WARN("VECTOR_TO_STRING requires a vector input");
    return RC::INVALID_ARGUMENT;
  }

  VectorType vector_type;
  string     output;
  RC         rc = vector_type.to_string(input, output);
  if (rc != RC::SUCCESS) {
    return rc;
  }

  result.set_string(output.c_str(), static_cast<int>(output.length()));
  return RC::SUCCESS;
}

RC FunctionExpr::calc_distance(const Value &left, const Value &right, Value &result) const
{
  if (left.attr_type() != AttrType::VECTORS || right.attr_type() != AttrType::VECTORS) {
    LOG_WARN("DISTANCE requires vector inputs");
    return RC::INVALID_ARGUMENT;
  }

  vector<float> left_vec  = left.get_vector();
  vector<float> right_vec = right.get_vector();

  if (left_vec.size() != right_vec.size()) {
    LOG_WARN("vectors must have the same dimension to compute distance");
    return RC::INVALID_ARGUMENT;
  }

  auto resolve_metric = [](const string &metric) -> int {
    string upper_metric(metric);
    std::transform(upper_metric.begin(), upper_metric.end(), upper_metric.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    if (upper_metric == "COSINE") {
      return 0;
    }
    if (upper_metric == "EUCLIDEAN") {
      return 1;
    }
    if (upper_metric == "DOT") {
      return 2;
    }
    return -1;
  };

  int metric_index = 1;  // 默认欧氏距离
  switch (func_type_) {
    case Type::DISTANCE: {
      if (additional_param_.attr_type() != AttrType::CHARS) {
        LOG_WARN("DISTANCE requires distance type string as third argument");
        return RC::INVALID_ARGUMENT;
      }
      metric_index = resolve_metric(additional_param_.get_string());
      if (metric_index < 0) {
        LOG_WARN("invalid distance type. expected COSINE, EUCLIDEAN, or DOT");
        return RC::INVALID_ARGUMENT;
      }
    } break;
    case Type::COSINE_DISTANCE: metric_index = 0; break;
    case Type::EUCLIDEAN_DISTANCE: metric_index = 1; break;
    case Type::DOT_PRODUCT: metric_index = 2; break;
    default: break;
  }

  float distance = 0.0f;
  switch (metric_index) {
    case 0: distance = compute_cosine_distance(left_vec, right_vec); break;
    case 1: distance = compute_euclidean_distance(left_vec, right_vec); break;
    case 2: distance = compute_dot_product(left_vec, right_vec); break;
    default: return RC::INVALID_ARGUMENT;
  }

  result.set_float(distance);
  return RC::SUCCESS;
}

namespace {

long double kahan_dot(const vector<float> &lhs, const vector<float> &rhs)
{
  const size_t count = std::min(lhs.size(), rhs.size());
  long double   sum  = 0.0L;
  long double   c    = 0.0L;
  for (size_t i = 0; i < count; i++) {
    const long double prod = static_cast<long double>(lhs[i]) * static_cast<long double>(rhs[i]);
    const long double y    = prod - c;
    const long double t    = sum + y;
    c                      = (t - sum) - y;
    sum                    = t;
  }
  return sum;
}

long double kahan_square_sum(const vector<float> &vec)
{
  long double sum = 0.0L;
  long double c   = 0.0L;
  for (float value : vec) {
    const long double square = static_cast<long double>(value) * static_cast<long double>(value);
    const long double y      = square - c;
    const long double t      = sum + y;
    c                        = (t - sum) - y;
    sum                      = t;
  }
  return sum;
}

long double kahan_diff_square_sum(const vector<float> &lhs, const vector<float> &rhs)
{
  const size_t count = std::min(lhs.size(), rhs.size());
  long double   sum  = 0.0L;
  long double   c    = 0.0L;
  for (size_t i = 0; i < count; i++) {
    const long double diff   = static_cast<long double>(lhs[i]) - static_cast<long double>(rhs[i]);
    const long double square = diff * diff;
    const long double y      = square - c;
    const long double t      = sum + y;
    c                        = (t - sum) - y;
    sum                      = t;
  }
  return sum;
}

}  // namespace

float FunctionExpr::compute_cosine_distance(const vector<float> &v1, const vector<float> &v2) const
{
  // 检查向量维度是否相同
  if (v1.size() != v2.size()) {
    LOG_ERROR("Vector dimensions mismatch: %zu vs %zu", v1.size(), v2.size());
    return 1.0f; // 或者抛出异常
  }
  
  const long double norm1_sq = kahan_square_sum(v1);
  const long double norm2_sq = kahan_square_sum(v2);
  const long double epsilon  = std::numeric_limits<long double>::epsilon();

  if (norm1_sq <= epsilon || norm2_sq <= epsilon) {
    return 1.0f;
  }

  const long double norm1             = std::sqrt(norm1_sq);
  const long double norm2             = std::sqrt(norm2_sq);
  const long double cosine_similarity = kahan_dot(v1, v2) / (norm1 * norm2);

  long double bounded_similarity = cosine_similarity;
  if (bounded_similarity > 1.0L) {
    bounded_similarity = 1.0L;
  } else if (bounded_similarity < -1.0L) {
    bounded_similarity = -1.0L;
  }

  return static_cast<float>(1.0L - bounded_similarity);
}

float FunctionExpr::compute_euclidean_distance(const vector<float> &v1, const vector<float> &v2) const
{
  const long double squared_sum = kahan_diff_square_sum(v1, v2);
  if (squared_sum <= 0.0L) {
    return 0.0f;
  }
  return static_cast<float>(std::sqrt(squared_sum));
}

float FunctionExpr::compute_dot_product(const vector<float> &v1, const vector<float> &v2) const
{
  return static_cast<float>(kahan_dot(v1, v2));
}

string FunctionExpr::format_date_string(const string &date_str, const string &format) const
{
  // 解析日期字符串 (假设格式为 YYYY-MM-DD)
  int year = 0, month = 0, day = 0;

  // 尝试解析日期
  // 程序不出现错误不可能解析失败
  if (sscanf(date_str.c_str(), "%d-%d-%d", &year, &month, &day) != 3) {
    ASSERT(false, "failed to parse date string");
  }

  // 月份名称数组
  const char *month_names[] = {"January",
      "February",
      "March",
      "April",
      "May",
      "June",
      "July",
      "August",
      "September",
      "October",
      "November",
      "December"};

  string result;
  size_t i = 0;

  while (i < format.length()) {
    if (format[i] == '%' && i + 1 < format.length()) {
      char specifier = format[i + 1];
      switch (specifier) {
        case 'Y':  // 四位年份
          result += std::to_string(year);
          break;
        case 'y':  // 两位年份
        {
          int short_year = year % 100;
          if (short_year < 10) {
            result += "0";
          }
          result += std::to_string(short_year);
        } break;
        case 'm':  // 两位月份（01-12）
          if (month < 10) {
            result += "0";
          }
          result += std::to_string(month);
          break;
        case 'd':  // 两位日期（01-31）
          if (day < 10) {
            result += "0";
          }
          result += std::to_string(day);
          break;
        case 'D':  // 日期（1-31）
          if (day % 10 == 1 && day != 11) {
            result += std::to_string(day) + "st";
          } else if (day % 10 == 2 && day != 12) {
            result += std::to_string(day) + "nd";
          } else if (day % 10 == 3 && day != 13) {
            result += std::to_string(day) + "rd";
          } else {
            result += std::to_string(day) + "th";
          }
          break;
        case 'M':  // 月份名称
          if (month >= 1 && month <= 12) {
            result += month_names[month - 1];
          } else {
            result += "Invalid";
          }
          break;
        default:  // 非法格式符，去掉 % 保留格式符字符
          result += specifier;
          break;
      }
      i += 2;  // 跳过 % 和格式符
    } else {
      result += format[i];
      i++;
    }
  }

  return result;
}

////////////////////////////////////////////////////////////////////////////////
// UnboundSubQueryExpr Implementation

UnboundSubQueryExpr::UnboundSubQueryExpr(ParsedSqlNode *parsed_sql_node) : parsed_sql_node_(parsed_sql_node) {}

UnboundSubQueryExpr::UnboundSubQueryExpr(unique_ptr<ParsedSqlNode> parsed_sql_node)
    : parsed_sql_node_(std::move(parsed_sql_node))
{}

unique_ptr<Expression> UnboundSubQueryExpr::copy() const
{
  // 未绑定的子查询表达式不应该被复制
  // 因为它只是一个临时的中间状态，会在绑定阶段被转换为 SubQueryExpr
  LOG_WARN("UnboundSubQueryExpr should not be copied");
  return nullptr;
}

////////////////////////////////////////////////////////////////////////////////
// SubQueryExpr Implementation

// ...existing code...

////////////////////////////////////////////////////////////////////////////////
// SubQueryExpr Implementation

SubQueryExpr::SubQueryExpr(SelectStmt *select_stmt)
    : select_stmt_(select_stmt), logical_operator_(nullptr), physical_operator_(nullptr)
{
  // 在设置 select_stmt 时判断是否是关联子查询
  if (select_stmt_) {
    // 收集子查询的 FROM 子句中的所有表，作为"内部表"
    unordered_set<Table *> subquery_tables;
    for (Table *table : select_stmt_->tables()) {
      subquery_tables.insert(table);
    }

    // 调用 is_correlated_subquery，传入子查询的表集合
    // 如果子查询引用了不在其 FROM 子句中的表，就是关联子查询
    is_correlated_ = is_correlated_subquery(subquery_tables);
  }
}

SubQueryExpr::~SubQueryExpr() = default;

unique_ptr<Expression> SubQueryExpr::copy() const
{
  // 子查询表达式的复制比较复杂，暂不支持
  LOG_WARN("SubQueryExpr copy is not fully implemented");
  return nullptr;
}

AttrType SubQueryExpr::value_type() const
{
  // 1. 优先从物理算子获取类型信息
  if (nullptr != physical_operator_) {
    if (physical_operator_->type() == PhysicalOperatorType::PROJECT) {
      ProjectPhysicalOperator *project_oper = static_cast<ProjectPhysicalOperator *>(physical_operator_.get());
      const vector<unique_ptr<Expression>> &projections = project_oper->expressions();

      if (!projections.empty()) {
        return projections[0]->value_type();
      } else {
        LOG_WARN("project physical operator has no projections");
        ASSERT(false, "project physical operator has no projections");
      }
    } else {
      LOG_WARN("unsupported physical operator type for subquery expression: %d",
               physical_operator_->type());
      ASSERT(false, "unsupported physical operator type for subquery expression");
    }
  }

  // 2. 物理算子不可用时，尝试从逻辑算子获取
  if (nullptr != logical_operator_) {
    if (logical_operator_->type() == LogicalOperatorType::PROJECTION) {
      ProjectLogicalOperator *project_oper = static_cast<ProjectLogicalOperator *>(logical_operator_.get());
      const vector<unique_ptr<Expression>> &projections = project_oper->expressions();

      if (!projections.empty()) {
        return projections[0]->value_type();
      } else {
        LOG_WARN("project logical operator has no projections");
        ASSERT(false, "project logical operator has no projections");
      }
    } else {
      LOG_WARN("unsupported logical operator type for subquery expression: %d",
               logical_operator_->type());
      ASSERT(false, "unsupported logical operator type for subquery expression");
    }
  }

  // 3. 逻辑算子也不可用时，尝试从 SelectStmt 获取
  if (nullptr != select_stmt_) {
    // 在某些早期阶段（比如表达式绑定刚完成时），query_expressions 可能还有效
    // 为了安全起见，我们只在前两种方式都失败时才尝试这个方法
    vector<unique_ptr<Expression>> &expressions = select_stmt_->query_expressions();
    if (!expressions.empty() && expressions[0]) {
      return expressions[0]->value_type();
    }
  }

  // 4. 所有方式都失败，返回 UNDEFINED
  LOG_WARN("cannot determine value type for subquery expression");
  return AttrType::UNDEFINED;
}

RC SubQueryExpr::execute_subquery(const Tuple *outer_tuple) const
{
  if (nullptr == physical_operator_) {
    LOG_WARN("subquery has no physical operator");
    return RC::INTERNAL;
  }

  // 打开物理算子，传入 nullptr 作为 trx，outer_tuple 用于关联子查询
  RC rc = physical_operator_->open(nullptr, const_cast<Tuple *>(outer_tuple));
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to open subquery physical operator. rc=%s", strrc(rc));
    return rc;
  }

  return RC::SUCCESS;
}

RC SubQueryExpr::get_value(const Tuple &tuple, Value &value) const
{
  // 如果是非关联子查询且已有缓存结果，直接返回缓存
  if (!is_correlated_ && has_cached_value_) {
    value = cached_value_;
    return RC::SUCCESS;
  }

  // 执行子查询
  RC rc = execute_subquery(&tuple);
  if (rc != RC::SUCCESS) {
    return rc;
  }

  // 获取第一行结果
  rc = physical_operator_->next();
  if (rc == RC::RECORD_EOF) {
    // 子查询没有返回结果，返回 NULL
    value.set_null();
    
    // 如果是非关联子查询，缓存结果
    if (!is_correlated_) {
      cached_value_ = value;
      has_cached_value_ = true;
    }
    
    physical_operator_->close();
    return RC::SUCCESS;
  }

  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get first row from subquery. rc=%s", strrc(rc));
    physical_operator_->close();
    return rc;
  }

  // 获取当前 tuple
  Tuple *result_tuple = physical_operator_->current_tuple();
  if (nullptr == result_tuple) {
    LOG_WARN("subquery returned null tuple");
    physical_operator_->close();
    return RC::INTERNAL;
  }

  // 检查子查询是否只返回一列
  if (result_tuple->cell_num() != 1) {
    LOG_WARN("scalar subquery must return exactly one column, but got %d", result_tuple->cell_num());
    physical_operator_->close();
    return RC::SUBQUERY_ILLEGAL;
  }

  // 获取单元格的值
  rc = result_tuple->cell_at(0, value);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get value from subquery result. rc=%s", strrc(rc));
    physical_operator_->close();
    return rc;
  }

  // 检查子查询是否返回多于一行
  rc = physical_operator_->next();
  if (rc == RC::SUCCESS) {
    LOG_WARN("scalar subquery returned more than one row");
    physical_operator_->close();
    return RC::SUBQUERY_ILLEGAL;
  } else if (rc != RC::RECORD_EOF) {
    LOG_WARN("unexpected error when checking subquery row count. rc=%s", strrc(rc));
    physical_operator_->close();
    return rc;
  }

  // 关闭物理算子
  rc = physical_operator_->close();
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to close subquery physical operator in get_value. rc=%s", strrc(rc));
    return rc;
  }

  // 如果是非关联子查询，缓存结果
  if (!is_correlated_) {
    cached_value_ = value;
    has_cached_value_ = true;
  }

  return RC::SUCCESS;
}

RC SubQueryExpr::try_get_value(Value &value) const
{
  // 尝试获取子查询的值，不依赖外部 Tuple
  // 这种情况下子查询不能是关联子查询（correlated subquery）
  if (is_correlated_) {
    LOG_WARN("cannot try_get_value on correlated subquery");
    return RC::INVALID_ARGUMENT;
  }

  if (nullptr == physical_operator_) {
    LOG_WARN("subquery has no physical operator");
    return RC::INTERNAL;
  }

  // 打开物理算子，传入 nullptr 作为 trx 和 outer_tuple
  RC rc = physical_operator_->open(nullptr, nullptr);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to open subquery physical operator. rc=%s", strrc(rc));
    return rc;
  }

  // 获取第一行结果
  rc = physical_operator_->next();
  if (rc == RC::RECORD_EOF) {
    // 子查询没有返回结果，返回 NULL
    value.set_null();
    physical_operator_->close();
    return RC::SUCCESS;
  }

  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get first row from subquery. rc=%s", strrc(rc));
    physical_operator_->close();
    return rc;
  }

  // 获取当前 tuple
  Tuple *result_tuple = physical_operator_->current_tuple();
  if (nullptr == result_tuple) {
    LOG_WARN("subquery returned null tuple");
    physical_operator_->close();
    return RC::INTERNAL;
  }

  // 检查子查询是否只返回一列
  if (result_tuple->cell_num() != 1) {
    LOG_WARN("scalar subquery must return exactly one column, but got %d", result_tuple->cell_num());
    physical_operator_->close();
    return RC::SUBQUERY_ILLEGAL;
  }

  // 获取单元格的值
  rc = result_tuple->cell_at(0, value);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get value from subquery result. rc=%s", strrc(rc));
    physical_operator_->close();
    return rc;
  }

  // 检查子查询是否返回多于一行
  rc = physical_operator_->next();
  if (rc == RC::SUCCESS) {
    LOG_WARN("scalar subquery returned more than one row");
    physical_operator_->close();
    return RC::SUBQUERY_ILLEGAL;
  } else if (rc != RC::RECORD_EOF) {
    LOG_WARN("unexpected error when checking subquery row count. rc=%s", strrc(rc));
    physical_operator_->close();
    return rc;
  }

  // 关闭物理算子
  rc = physical_operator_->close();
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to close subquery physical operator in try_get_value. rc=%s", strrc(rc));
    return rc;
  }
  return RC::SUCCESS;
}

RC SubQueryExpr::get_tuple(const Tuple &outer_tuple, unique_ptr<ValueListTuple> &result_tuple) const
{
  // 如果是非关联子查询且已有缓存结果，直接返回缓存的副本
  if (!is_correlated_ && has_cached_tuple_) {
    // 创建缓存 tuple 的副本
    result_tuple = make_unique<ValueListTuple>();

    // 通过 make 方法从缓存的 tuple 复制数据
    RC rc = ValueListTuple::make(*cached_tuple_, *result_tuple);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to copy cached tuple. rc=%s", strrc(rc));
      return rc;
    }
  }

  // 执行子查询
  RC rc = execute_subquery(&outer_tuple);
  if (rc != RC::SUCCESS) {
    return rc;
  }

  // 创建结果 tuple
  result_tuple = make_unique<ValueListTuple>();
  vector<Value>         cells;
  vector<TupleCellSpec> specs;

  // 获取子查询的列数
  int column_count = 0;

  // 遍历所有结果行
  while (RC::SUCCESS == (rc = physical_operator_->next())) {
    Tuple *current = physical_operator_->current_tuple();
    if (nullptr == current) {
      LOG_WARN("subquery returned null tuple");
      physical_operator_->close();
      return RC::INTERNAL;
    }

    column_count = current->cell_num();

    // IN/NOT IN 子查询只能返回一列
    if (column_count != 1) {
      LOG_WARN("IN subquery must return exactly one column, but got %d", column_count);
      physical_operator_->close();
      return RC::SUBQUERY_ILLEGAL;
    }

    // 获取列规格，即使一列的规格都是相同的，但还是每次都获取，保证spec 和 cell 一一对应
    for (int i = 0; i < column_count; ++i) {
      TupleCellSpec spec;
      rc = current->spec_at(i, spec);
      if (rc != RC::SUCCESS) {
        physical_operator_->close();
        return rc;
      }
      specs.push_back(spec);
    }

    // 获取当前行的所有单元格值
    for (int i = 0; i < column_count; ++i) {
      Value cell;
      rc = current->cell_at(i, cell);
      if (rc != RC::SUCCESS) {
        LOG_WARN("failed to get cell value from subquery. rc=%s", strrc(rc));
        physical_operator_->close();
        return rc;
      }
      cells.push_back(cell);
    }
  }

  // 检查是否正常结束
  if (rc != RC::RECORD_EOF) {
    LOG_WARN("unexpected error when fetching subquery results. rc=%s", strrc(rc));
    physical_operator_->close();
    return rc;
  }

  // 关闭物理算子
  rc = physical_operator_->close();
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to close subquery physical operator in get_tuple. rc=%s", strrc(rc));
    return rc;
  }

  // 设置结果 tuple
  result_tuple->set_names(specs);
  result_tuple->set_cells(cells);

  // 如果是非关联子查询，缓存结果
  if (!is_correlated_) {
    cached_tuple_ = make_unique<ValueListTuple>();
    cached_tuple_->set_names(specs);
    cached_tuple_->set_cells(cells);
    has_cached_tuple_ = true;
  }

  return RC::SUCCESS;
}

RC SubQueryExpr::check_exists(const Tuple &outer_tuple, bool &exists) const
{
  // 如果是非关联子查询且已有缓存结果，直接返回缓存
  if (!is_correlated_ && has_cached_exists_) {
    exists = cached_exists_result_;
    return RC::SUCCESS;
  }

  // 执行子查询
  RC rc = execute_subquery(&outer_tuple);
  if (rc != RC::SUCCESS) {
    return rc;
  }

  // 尝试获取第一行
  rc = physical_operator_->next();

  if (rc == RC::SUCCESS) {
    // 有至少一行结果
    exists = true;
  } else if (rc == RC::RECORD_EOF) {
    // 没有结果
    exists = false;
  } else {
    // 发生错误
    LOG_WARN("failed to check subquery existence. rc=%s", strrc(rc));
    physical_operator_->close();
    return rc;
  }

  // 关闭物理算子
  rc = physical_operator_->close();
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to close subquery physical operator in check_exists. rc=%s", strrc(rc));
    return rc;
  }

  // 如果是非关联子查询，缓存结果
  if (!is_correlated_) {
    cached_exists_result_ = exists;
    has_cached_exists_ = true;
  }

  return RC::SUCCESS;
}

void SubQueryExpr::set_select_stmt(unique_ptr<SelectStmt> stmt) 
{ 
  select_stmt_ = std::move(stmt); 
}

bool SubQueryExpr::is_correlated_subquery(const unordered_set<Table *> &subquery_tables) const
{
  if (!select_stmt_) {
    return false;
  }

  // 遍历子查询的所有表达式，检查是否引用了不在子查询 FROM 子句中的表
  // 检查 SELECT 子句
  for (const auto &expr : select_stmt_->query_expressions()) {
    if (check_expression_references_outer_tables(expr.get(), subquery_tables)) {
      return true;
    }
  }

  // 检查 WHERE 子句
  if (select_stmt_->filter_stmt()) {
    for (FilterUnit *unit : select_stmt_->filter_stmt()->filter_units()) {
      if (unit->left() && check_expression_references_outer_tables(unit->left().get(), subquery_tables)) {
        return true;
      }
      if (unit->right() && check_expression_references_outer_tables(unit->right().get(), subquery_tables)) {
        return true;
      }
    }
  }

  // 检查 GROUP BY 子句
  for (const auto &expr : select_stmt_->group_by()) {
    if (check_expression_references_outer_tables(expr.get(), subquery_tables)) {
      return true;
    }
  }

  // 检查 HAVING 子句
  if (select_stmt_->having_filter_stmt()) {
    for (FilterUnit *unit : select_stmt_->having_filter_stmt()->filter_units()) {
      if (unit->left() && check_expression_references_outer_tables(unit->left().get(), subquery_tables)) {
        return true;
      }
      if (unit->right() && check_expression_references_outer_tables(unit->right().get(), subquery_tables)) {
        return true;
      }
    }
  }

  // 检查 ORDER BY 子句
  for (const auto &order_by_node : select_stmt_->order_by()) {
    if (order_by_node.expr && check_expression_references_outer_tables(order_by_node.expr.get(), subquery_tables)) {
      return true;
    }
  }

  return false;
}

bool SubQueryExpr::check_expression_references_outer_tables(const Expression *expr, const unordered_set<Table *> &subquery_tables) const
{
  if (!expr) {
    return false;
  }

  switch (expr->type()) {
    case ExprType::FIELD: {
      const FieldExpr *field_expr = static_cast<const FieldExpr *>(expr);
      const Table *field_table = field_expr->field().table();
      // 如果字段引用的表不在子查询的 FROM 子句中，说明引用了外层表
      if (field_table && subquery_tables.find(const_cast<Table *>(field_table)) == subquery_tables.end()) {
        return true;
      }
      break;
    }

    case ExprType::COMPARISON: {
      const ComparisonExpr *comp_expr = static_cast<const ComparisonExpr *>(expr);
      // 移除 const 限定符以访问 left() 和 right()
      ComparisonExpr *non_const_comp = const_cast<ComparisonExpr *>(comp_expr);
      if (non_const_comp->left() && check_expression_references_outer_tables(non_const_comp->left().get(), subquery_tables)) {
        return true;
      }
      if (non_const_comp->right() && check_expression_references_outer_tables(non_const_comp->right().get(), subquery_tables)) {
        return true;
      }
      break;
    }

    case ExprType::CONJUNCTION: {
      const ConjunctionExpr *conj_expr = static_cast<const ConjunctionExpr *>(expr);
      // 移除 const 限定符以访问 children()
      ConjunctionExpr *non_const_conj = const_cast<ConjunctionExpr *>(conj_expr);
      for (const auto &child : non_const_conj->children()) {
        if (check_expression_references_outer_tables(child.get(), subquery_tables)) {
          return true;
        }
      }
      break;
    }

    case ExprType::ARITHMETIC: {
      const ArithmeticExpr *arith_expr = static_cast<const ArithmeticExpr *>(expr);
      // 移除 const 限定符以访问 left() 和 right()
      ArithmeticExpr *non_const_arith = const_cast<ArithmeticExpr *>(arith_expr);
      if (non_const_arith->left() && check_expression_references_outer_tables(non_const_arith->left().get(), subquery_tables)) {
        return true;
      }
      if (non_const_arith->right() && check_expression_references_outer_tables(non_const_arith->right().get(), subquery_tables)) {
        return true;
      }
      break;
    }

    case ExprType::AGGREGATION: {
      const AggregateExpr *agg_expr = static_cast<const AggregateExpr *>(expr);
      if (agg_expr->child() && check_expression_references_outer_tables(agg_expr->child().get(), subquery_tables)) {
        return true;
      }
      break;
    }

    case ExprType::CAST: {
      const CastExpr *cast_expr = static_cast<const CastExpr *>(expr);
      // 移除 const 限定符以访问 child()
      CastExpr *non_const_cast = const_cast<CastExpr *>(cast_expr);
      if (non_const_cast->child() && check_expression_references_outer_tables(non_const_cast->child().get(), subquery_tables)) {
        return true;
      }
      break;
    }

    case ExprType::FUNCTION: {
      const FunctionExpr *func_expr = static_cast<const FunctionExpr *>(expr);
      if (func_expr->child() && check_expression_references_outer_tables(func_expr->child().get(), subquery_tables)) {
        return true;
      }
      break;
    }

    case ExprType::SUBQUERY: {
      // 嵌套子查询：检查嵌套的子查询是否是关联子查询
      const SubQueryExpr *subquery_expr = static_cast<const SubQueryExpr *>(expr);
      // 如果嵌套的子查询是关联子查询，说明它引用了外层的表，那么当前子查询也应该被视为关联子查询。
      // 事实上，这不一定正确，若果嵌套子查询引用的外层表正好在当前子查询的 FROM 子句中，则不应将本子查询视为关联子查询。但为了简化逻辑，我们这里直接返回 true，将一个非关联子查询误判为关联子查询是安全的。
      if (subquery_expr->is_correlated_) {
        return true;
      }
      break;
    }

    default:
      break;
  }

  return false;
}

void SubQueryExpr::clear_cache()
{
  has_cached_value_ = false;
  cached_value_.set_null();
  
  has_cached_tuple_ = false;
  cached_tuple_.reset();
  
  has_cached_exists_ = false;
  cached_exists_result_ = false;
}

void SubQueryExpr::set_logical_operator(unique_ptr<LogicalOperator> oper) { logical_operator_ = std::move(oper); }

void SubQueryExpr::set_physical_operator(unique_ptr<PhysicalOperator> oper) { physical_operator_ = std::move(oper); }

RC SubQueryExpr::column_count(int &count) const
{
  if (nullptr == physical_operator_) {
    return RC::INTERNAL;
  }

  // 将物理算子转换为 ProjectPhysicalOperator
  if (physical_operator_->type() != PhysicalOperatorType::PROJECT) {
    LOG_WARN("subquery's top physical operator is not PROJECT");
    return RC::INTERNAL;
  }

  ProjectPhysicalOperator *project_oper = static_cast<ProjectPhysicalOperator *>(physical_operator_.get());
  count = project_oper->expressions().size();
  return RC::SUCCESS;
}