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

#pragma once

#include "common/lang/string.h"
#include "common/lang/memory.h"
#include "common/lang/unordered_set.h"
#include <utility>
#include "common/value.h"
#include "storage/field/field.h"
#include "sql/expr/aggregator.h"
#include "storage/common/chunk.h"
#include "sql/parser/parse_defs.h"
#include "storage/common/chunk.h"

class Tuple;
class View;

/**
 * @defgroup Expression
 * @brief 表达式
 */

/**
 * @brief 表达式类型
 * @ingroup Expression
 */
enum class ExprType
{
  NONE,
  STAR,                 ///< 星号，表示所有字段，即 select * from ...
  UNBOUND_FIELD,        ///< 未绑定的字段，需要在resolver阶段解析为FieldExpr
  UNBOUND_AGGREGATION,  ///< 未绑定的聚合函数，需要在resolver阶段解析为AggregateExpr
  UNBOUND_SUBQUERY,     ///< 未绑定的子查询表达式，需要在resolver阶段解析为 SubQueryExpr
  MATCH_AGAINST,        ///< MATCH(...) AGAINST(...) 表达式
  TOKENIZE,             ///< TOKENIZE(expr, expr) 函数表达式

  FIELD,        ///< 字段。在实际执行时，根据行数据内容提取对应字段的值
  VALUE,        ///< 常量值
  VALUE_LIST,   ///< 值列表，用于 IN 操作符
  CAST,         ///< 需要做类型转换的表达式
  COMPARISON,   ///< 需要做比较的表达式
  CONJUNCTION,  ///< 多个表达式使用同一种关系(AND或OR)来联结
  ARITHMETIC,   ///< 算术运算
  AGGREGATION,  ///< 聚合运算
  FUNCTION,     ///< 函数运算
  SUBQUERY,      ///< 子查询表达式
};

/**
 * @brief 表达式的抽象描述
 * @ingroup Expression
 * @details 在SQL的元素中，任何需要得出值的元素都可以使用表达式来描述
 * 比如获取某个字段的值、比较运算、类型转换
 * 当然还有一些当前没有实现的表达式，比如算术运算。
 *
 * 通常表达式的值，是在真实的算子运算过程中，拿到具体的tuple后
 * 才能计算出来真实的值。但是有些表达式可能就表示某一个固定的
 * 值，比如ValueExpr。
 *
 * TODO 区分unbound和bound的表达式
 */
class Expression
{
public:
  Expression() = default;

  virtual ~Expression() = default;

  /**
   * @brief 复制表达式，应该要注意，这个函数要少用，因为目前的实现并没有拷贝表达式的 name_ 和 alias_ 字段，一些表达式甚至还没有拷贝其他字段
   */
  virtual unique_ptr<Expression> copy() const = 0;

  /**
   * @brief 判断两个表达式是否相等
   */
  virtual bool equal(const Expression &other) const { return false; }
  /**
   * @brief 根据具体的tuple，来计算当前表达式的值。tuple有可能是一个具体某个表的行数据
   */
  virtual RC get_value(const Tuple &tuple, Value &value) const = 0;

  /**
   * @brief 在没有实际运行的情况下，也就是无法获取tuple的情况下，尝试获取表达式的值
   * @details 有些表达式的值是固定的，比如ValueExpr，这种情况下可以直接获取值
   */
  virtual RC try_get_value(Value &value) const { return RC::UNIMPLEMENTED; }

  /**
   * @brief 从 `chunk` 中获取表达式的计算结果 `column`
   */
  virtual RC get_column(Chunk &chunk, Column &column) { return RC::UNIMPLEMENTED; }

  /**
   * @brief 表达式的类型
   * 可以根据表达式类型来转换为具体的子类
   */
  virtual ExprType type() const = 0;

  /**
   * @brief 表达式值的类型
   * @details 一个表达式运算出结果后，只有一个值
   */
  virtual AttrType value_type() const = 0;

  /**
   * @brief 表达式值的长度
   */
  virtual int value_length() const { return -1; }

  /**
   * @brief 表达式的名字，比如是字段名称，或者用户在执行SQL语句时输入的内容
   */
  virtual const char *name() const { return name_.c_str(); }
  virtual const char *alias() const { return alias_.c_str(); }
  virtual void        set_name(string name) { name_ = name; }
  virtual void       set_alias(string alias) { alias_ = alias; }

  /**
   * @brief 表达式在下层算子返回的 chunk 中的位置
   */
  virtual int  pos() const { return pos_; }
  virtual void set_pos(int pos) { pos_ = pos; }

  /**
   * @brief 用于 ComparisonExpr 获得比较结果 `select`。
   */
  virtual RC eval(Chunk &chunk, vector<uint8_t> &select) { return RC::UNIMPLEMENTED; }

protected:
  /**
   * @brief 表达式在下层算子返回的 chunk 中的位置
   * @details 当 pos_ = -1 时表示下层算子没有在返回的 chunk 中计算出该表达式的计算结果，
   * 当 pos_ >= 0时表示在下层算子中已经计算出该表达式的值（比如聚合表达式），且该表达式对应的结果位于
   * chunk 中 下标为 pos_ 的列中。
   */
  int pos_ = -1;

private:
  string name_;
  // 增加 alias 字段，用于存储表达式的别名
  string alias_;
};

class StarExpr : public Expression
{
public:
  StarExpr() : table_name_() {}
  StarExpr(const char *table_name) : table_name_(table_name) {}
  virtual ~StarExpr() = default;

  unique_ptr<Expression> copy() const override { return make_unique<StarExpr>(table_name_.c_str()); }

  ExprType type() const override { return ExprType::STAR; }
  AttrType value_type() const override { return AttrType::UNDEFINED; }

  RC get_value(const Tuple &tuple, Value &value) const override { return RC::UNIMPLEMENTED; }  // 不需要实现

  const char *table_name() const { return table_name_.c_str(); }

private:
  string table_name_;
};

class UnboundFieldExpr : public Expression
{
public:
  UnboundFieldExpr(const string &table_name, const string &field_name)
      : table_name_(table_name), field_name_(field_name)
  {}

  virtual ~UnboundFieldExpr() = default;

  unique_ptr<Expression> copy() const override { return make_unique<UnboundFieldExpr>(table_name_, field_name_); }

  ExprType type() const override { return ExprType::UNBOUND_FIELD; }
  AttrType value_type() const override { return AttrType::UNDEFINED; }

  RC get_value(const Tuple &tuple, Value &value) const override { return RC::INTERNAL; }

  const char *table_name() const { return table_name_.c_str(); }
  const char *field_name() const { return field_name_.c_str(); }

private:
  string table_name_;
  string field_name_;
};

/**
 * @brief 字段表达式
 * @ingroup Expression
 */
class FieldExpr : public Expression
{
public:
  FieldExpr() = default;
  FieldExpr(const Table *table, const FieldMeta *field) : field_(table, field), is_view_field_(false) {}
  FieldExpr(const Field &field) : field_(field), is_view_field_(false) {}
  
  // 新增：用于视图字段的构造函数
  FieldExpr(const View *view, int column_index, const string &column_name) 
      : is_view_field_(true), view_(view), view_column_index_(column_index), view_column_name_(column_name) {}

  virtual ~FieldExpr() = default;

  bool equal(const Expression &other) const override;

  unique_ptr<Expression> copy() const override { 
    if (is_view_field_) {
      return make_unique<FieldExpr>(view_, view_column_index_, view_column_name_);
    }
    return make_unique<FieldExpr>(field_); 
  }

  ExprType type() const override { return ExprType::FIELD; }
  AttrType value_type() const override;
  int      value_length() const override;

  Field &field() { return field_; }

  const Field &field() const { return field_; }

  const char *table_name() const;
  const char *field_name() const;
  
  // 新增：判断是否为视图字段
  bool is_view_field() const { return is_view_field_; }
  
  // 新增：获取视图相关信息
  const View *view() const { return view_; }
  int view_column_index() const { return view_column_index_; }
  const string &view_column_name() const { return view_column_name_; }

  RC get_column(Chunk &chunk, Column &column) override;

  RC get_value(const Tuple &tuple, Value &value) const override;

  // 新增：设置和获取表别名
  void set_table_alias(const string &alias) { table_alias_ = alias; }
  const string &table_alias() const { return table_alias_; }

private:
  Field field_;
  
  // 新增：视图相关成员
  bool is_view_field_ = false;              ///< 是否为视图字段
  const View *view_ = nullptr;              ///< 所属视图
  int view_column_index_ = -1;              ///< 在视图中的列索引
  string view_column_name_;                 ///< 视图列名
  string table_alias_;                      ///< 表别名（如果使用了别名）
};

/**
 * @brief 常量值表达式
 * @ingroup Expression
 */
class ValueExpr : public Expression
{
public:
  ValueExpr() = default;
  explicit ValueExpr(const Value &value) : value_(value) {}

  virtual ~ValueExpr() = default;

  bool equal(const Expression &other) const override;

  unique_ptr<Expression> copy() const override { return make_unique<ValueExpr>(value_); }

  RC get_value(const Tuple &tuple, Value &value) const override;
  RC get_column(Chunk &chunk, Column &column) override;
  RC try_get_value(Value &value) const override
  {
    value = value_;
    return RC::SUCCESS;
  }

  ExprType type() const override { return ExprType::VALUE; }
  AttrType value_type() const override { return value_.attr_type(); }
  int      value_length() const override { return value_.length(); }

  void         get_value(Value &value) const { value = value_; }
  const Value &get_value() const { return value_; }

private:
  Value value_;
};

/**
 * @brief 值列表表达式，用于 IN 操作符
 * @ingroup Expression
 */
class ValueListExpr : public Expression
{
public:
  ValueListExpr() = default;
  explicit ValueListExpr(vector<Value> &&values) : values_(std::move(values)) {}
  explicit ValueListExpr(const vector<Value> &values) : values_(values) {}

  virtual ~ValueListExpr() = default;

  unique_ptr<Expression> copy() const override { return make_unique<ValueListExpr>(values_); }

  RC get_value(const Tuple &tuple, Value &value) const override 
  { 
    // 值列表不能直接作为单个值使用
    return RC::INTERNAL; 
  }

  ExprType type() const override { return ExprType::VALUE_LIST; }
  AttrType value_type() const override { return values_.empty() ? AttrType::UNDEFINED : values_[0].attr_type(); }

  const vector<Value> &get_values() const { return values_; }
  size_t size() const { return values_.size(); }

private:
  vector<Value> values_;
};

/**
 * @brief 类型转换表达式
 * @ingroup Expression
 */
class CastExpr : public Expression
{
public:
  CastExpr(unique_ptr<Expression> child, AttrType cast_type);
  virtual ~CastExpr();

  unique_ptr<Expression> copy() const override { return make_unique<CastExpr>(child_->copy(), cast_type_); }

  ExprType type() const override { return ExprType::CAST; }

  RC get_value(const Tuple &tuple, Value &value) const override;
  RC get_column(Chunk &chunk, Column &column) override;

  RC try_get_value(Value &value) const override;

  AttrType value_type() const override { return cast_type_; }

  unique_ptr<Expression> &child() { return child_; }

private:
  RC cast(const Value &value, Value &cast_value) const;

private:
  unique_ptr<Expression> child_;      ///< 从这个表达式转换
  AttrType               cast_type_;  ///< 想要转换成这个类型
};

/**
 * @brief 比较表达式
 * @ingroup Expression
 */
class ComparisonExpr : public Expression
{
public:
  ComparisonExpr(CompOp comp, unique_ptr<Expression> left, unique_ptr<Expression> right);
  virtual ~ComparisonExpr();

  ExprType type() const override { return ExprType::COMPARISON; }
  RC       get_value(const Tuple &tuple, Value &value) const override;
  AttrType value_type() const override { return AttrType::BOOLEANS; }
  CompOp   comp() const { return comp_; }

  unique_ptr<Expression> copy() const override
  {
    return make_unique<ComparisonExpr>(comp_, left_->copy(), right_->copy());
  }

  /**
   * @brief 根据 ComparisonExpr 获得 `select` 结果。
   * select 的长度与chunk 的行数相同，表示每一行在ComparisonExpr 计算后是否会被输出。
   */
  RC eval(Chunk &chunk, vector<uint8_t> &select) override;

  unique_ptr<Expression> &left() { return left_; }
  unique_ptr<Expression> &right() { return right_; }

  /**
   * 尝试在没有tuple的情况下获取当前表达式的值
   * 在优化的时候，可能会使用到
   */
  RC try_get_value(Value &value) const override;

  /**
   * compare the two tuple cells
   * @param value the result of comparison
   */
  RC compare_value(const Value &left, const Value &right, bool &value) const;

  template <typename T>
  RC compare_column(const Column &left, const Column &right, vector<uint8_t> &result) const;

private:
  CompOp                 comp_;
  unique_ptr<Expression> left_;
  unique_ptr<Expression> right_;
};

/**
 * @brief 联结表达式
 * @ingroup Expression
 * 多个表达式使用同一种关系(AND或OR)来联结
 * 当前miniob仅有AND操作
 */
class ConjunctionExpr : public Expression
{
public:
  enum class Type
  {
    AND,
    OR
  };

public:
  ConjunctionExpr(Type type, vector<unique_ptr<Expression>> &children);
  virtual ~ConjunctionExpr() = default;

  unique_ptr<Expression> copy() const override
  {
    vector<unique_ptr<Expression>> children;
    for (auto &child : children_) {
      children.emplace_back(child->copy());
    }
    return make_unique<ConjunctionExpr>(conjunction_type_, children);
  }

  ExprType type() const override { return ExprType::CONJUNCTION; }
  AttrType value_type() const override { return AttrType::BOOLEANS; }
  RC       get_value(const Tuple &tuple, Value &value) const override;

  Type conjunction_type() const { return conjunction_type_; }

  vector<unique_ptr<Expression>> &children() { return children_; }

private:
  Type                           conjunction_type_;
  vector<unique_ptr<Expression>> children_;
};

/**
 * @brief 算术表达式
 * @ingroup Expression
 */
class ArithmeticExpr : public Expression
{
public:
  enum class Type
  {
    ADD,
    SUB,
    MUL,
    DIV,
    NEGATIVE,
  };

public:
  ArithmeticExpr(Type type, Expression *left, Expression *right);
  ArithmeticExpr(Type type, unique_ptr<Expression> left, unique_ptr<Expression> right);
  virtual ~ArithmeticExpr() = default;

  unique_ptr<Expression> copy() const override
  {
    if (right_) {
      return make_unique<ArithmeticExpr>(arithmetic_type_, left_->copy(), right_->copy());
    } else {
      return make_unique<ArithmeticExpr>(arithmetic_type_, left_->copy(), nullptr);
    }
  }

  bool     equal(const Expression &other) const override;
  ExprType type() const override { return ExprType::ARITHMETIC; }

  AttrType value_type() const override;
  int value_length() const override { return std::max(left_->value_length(), right_ ? right_->value_length() : 0); };

  RC get_value(const Tuple &tuple, Value &value) const override;

  RC get_column(Chunk &chunk, Column &column) override;

  RC try_get_value(Value &value) const override;

  Type arithmetic_type() const { return arithmetic_type_; }

  unique_ptr<Expression> &left() { return left_; }
  unique_ptr<Expression> &right() { return right_; }

private:
  RC calc_value(const Value &left_value, const Value &right_value, Value &value) const;

  RC calc_column(const Column &left_column, const Column &right_column, Column &column) const;

  template <bool LEFT_CONSTANT, bool RIGHT_CONSTANT>
  RC execute_calc(const Column &left, const Column &right, Column &result, Type type, AttrType attr_type) const;

private:
  Type                   arithmetic_type_;
  unique_ptr<Expression> left_;
  unique_ptr<Expression> right_;
};

class UnboundAggregateExpr : public Expression
{
public:
  UnboundAggregateExpr(const char *aggregate_name, Expression *child);
  UnboundAggregateExpr(const char *aggregate_name, unique_ptr<Expression> child);
  virtual ~UnboundAggregateExpr() = default;

  ExprType type() const override { return ExprType::UNBOUND_AGGREGATION; }

  unique_ptr<Expression> copy() const override
  {
    return make_unique<UnboundAggregateExpr>(aggregate_name_.c_str(), child_->copy());
  }

  const char *aggregate_name() const { return aggregate_name_.c_str(); }

  unique_ptr<Expression> &child() { return child_; }

  RC       get_value(const Tuple &tuple, Value &value) const override { return RC::INTERNAL; }
  AttrType value_type() const override { return child_->value_type(); }

private:
  string                 aggregate_name_;
  unique_ptr<Expression> child_;
};

class AggregateExpr : public Expression
{
public:
  enum class Type
  {
    COUNT,
    SUM,
    AVG,
    MAX,
    MIN,
  };

public:
  AggregateExpr(Type type, Expression *child);
  AggregateExpr(Type type, unique_ptr<Expression> child);
  virtual ~AggregateExpr() = default;

  bool equal(const Expression &other) const override;

  unique_ptr<Expression> copy() const override { return make_unique<AggregateExpr>(aggregate_type_, child_->copy()); }

  ExprType type() const override { return ExprType::AGGREGATION; }

  AttrType value_type() const override
  {
    if (aggregate_type_ == Type::COUNT) {
      return AttrType::INTS;
    } else if (aggregate_type_ == Type::AVG) {
      return AttrType::FLOATS;
    } else {
      return child_->value_type();
    }
  }
  int value_length() const override
  {
    if (aggregate_type_ == Type::COUNT) {
      return sizeof(int);
    } else if (aggregate_type_ == Type::AVG) {
      return sizeof(float);
    } else {
      return child_->value_length();
    }
  }

  RC get_value(const Tuple &tuple, Value &value) const override;

  RC get_column(Chunk &chunk, Column &column) override;

  Type aggregate_type() const { return aggregate_type_; }

  unique_ptr<Expression> &child() { return child_; }

  const unique_ptr<Expression> &child() const { return child_; }

  unique_ptr<Aggregator> create_aggregator() const;

public:
  static RC type_from_string(const char *type_str, Type &type);

private:
  Type                   aggregate_type_;
  unique_ptr<Expression> child_;
};

// 在 AggregateExpr 类之后添加

/**
 * @brief 函数表达式
 * @ingroup Expression
 */
class FunctionExpr : public Expression
{
public:
  enum class Type
  {
    LENGTH,
    ROUND,
    DATE_FORMAT,
    STRING_TO_VECTOR,
    VECTOR_TO_STRING,
    DISTANCE,
    COSINE_DISTANCE,
    EUCLIDEAN_DISTANCE,
    DOT_PRODUCT,
    UNSUPPORTED
  };
  
public:
  FunctionExpr(Type type, Expression *child, Value addtional_param);
  FunctionExpr(Type type, unique_ptr<Expression> child, Value additional_param);
  FunctionExpr(Type type, Expression *first_child, Expression *second_child, Value additional_param);
  FunctionExpr(Type type, unique_ptr<Expression> first_child, unique_ptr<Expression> second_child, Value additional_param);
  virtual ~FunctionExpr() = default;

  unique_ptr<Expression> copy() const override
  {
    unique_ptr<Expression> first_child_copy;
    unique_ptr<Expression> second_child_copy;
    if (child_) {
      first_child_copy = child_->copy();
    }
    if (second_child_) {
      second_child_copy = second_child_->copy();
    }
    return make_unique<FunctionExpr>(func_type_, std::move(first_child_copy), std::move(second_child_copy), additional_param_);
  }

  bool equal(const Expression &other) const override;
  ExprType type() const override { return ExprType::FUNCTION; }

  AttrType value_type() const override;
  int      value_length() const override;

  RC get_value(const Tuple &tuple, Value &value) const override;
  RC get_column(Chunk &chunk, Column &column) override{
    return RC::UNIMPLEMENTED;
  };
  RC try_get_value(Value &value) const override;

  Type func_type() const { return func_type_; }
  unique_ptr<Expression> &child() { return child_; }
  const unique_ptr<Expression> &child() const { return child_; }
  unique_ptr<Expression> &second_child() { return second_child_; }
  const unique_ptr<Expression> &second_child() const { return second_child_; }
  const Value &additional_param() const { return additional_param_; }

private:
  RC calc_length(const Value &input, Value &result) const;
  RC calc_round(const Value &input, Value &result) const;
  RC calc_date_format(const Value &input, Value &result) const;
  RC calc_string_to_vector(const Value &input, Value &result) const;
  RC calc_vector_to_string(const Value &input, Value &result) const;
  RC calc_distance(const Value &left, const Value &right, Value &result) const;
  float compute_cosine_distance(const vector<float> &v1, const vector<float> &v2) const;
  float compute_euclidean_distance(const vector<float> &v1, const vector<float> &v2) const;
  float compute_dot_product(const vector<float> &v1, const vector<float> &v2) const;

  string format_date_string(const string &date_str, const string &format) const;

private:
  FunctionExpr::Type     func_type_;  ///< 函数名称
  unique_ptr<Expression> child_;      ///< 函数参数表达式
  unique_ptr<Expression> second_child_; ///< 可选的第二个参数表达式
  Value                  additional_param_; ///< 函数的附加参数，比如 ROUND 的小数位数，DATE_FORMAT 的格式字符串
};

/**
 * @brief 未绑定的子查询表达式（语法解析阶段创建）
 * @ingroup Expression
 * @details 在语法解析阶段创建，仅包含 ParsedSqlNode，
 * 在表达式绑定阶段会被转换为 SubQueryExpr
 */
class UnboundSubQueryExpr : public Expression
{
public:
  explicit UnboundSubQueryExpr(ParsedSqlNode *parsed_sql_node);
  explicit UnboundSubQueryExpr(unique_ptr<ParsedSqlNode> parsed_sql_node);
  virtual ~UnboundSubQueryExpr() = default;

  // 复制函数仅用于占位，实际不会调用，不支持复制
  unique_ptr<Expression> copy() const override;

  ExprType type() const override { return ExprType::UNBOUND_SUBQUERY; }
  AttrType value_type() const override { return AttrType::UNDEFINED; }

  // 未绑定状态下不能获取值
  RC get_value(const Tuple &tuple, Value &value) const override { return RC::INTERNAL; }

  /**
   * @brief 获取解析后的 SQL 节点
   */
  ParsedSqlNode *parsed_sql_node() const { return parsed_sql_node_.get(); }

  /**
   * @brief 释放并返回 ParsedSqlNode 的所有权
   * @details 在绑定阶段使用，转移所有权给 SubQueryExpr
   */
  unique_ptr<ParsedSqlNode> release_parsed_sql_node() { return std::move(parsed_sql_node_); }

private:
  unique_ptr<ParsedSqlNode> parsed_sql_node_;  ///< 解析后的 SQL 节点
};

// 前向声明
class SelectStmt;
class LogicalOperator;
class PhysicalOperator;
class ValueListTuple;

/**
 * @brief 子查询表达式（表达式绑定阶段创建）
 * @ingroup Expression
 * @details 在表达式绑定阶段创建，包含 SelectStmt、LogicalOperator 和 PhysicalOperator
 * 用于在 WHERE 子句中执行子查询
 */
class SubQueryExpr : public Expression
{
public:
  SubQueryExpr() = default;
  explicit SubQueryExpr(SelectStmt* select_stmt);
  // 若在头文件中使用 = default，编译器会在这里生成析构函数的实现，而此时 LogicalOperator 和 PhysicalOperator 是不完整类型（只有前向声明），导致编译错误
  virtual ~SubQueryExpr();

  unique_ptr<Expression> copy() const override;

  ExprType type() const override { return ExprType::SUBQUERY; }
  AttrType value_type() const override;
  // ==================== 成员访问接口 ====================

  SelectStmt *select_stmt() const { return select_stmt_.get(); }

  void set_select_stmt(unique_ptr<SelectStmt> stmt);

  LogicalOperator *logical_operator() const { return logical_operator_.get(); }

  void set_logical_operator(unique_ptr<LogicalOperator> oper);

  PhysicalOperator *physical_operator() const { return physical_operator_.get(); }

  void set_physical_operator(unique_ptr<PhysicalOperator> oper);

  // ==================== 子查询特性 ====================
  /**
   * @brief 获取子查询返回的列数
   * @details 用于验证 IN/NOT IN 子查询只能返回一列
   */
  RC column_count(int &count) const;

  /**
   * @brief 获取子查询的单个值（用于标量子查询和比较运算）
   * @details 执行子查询的物理算子，获取结果，确保结果只有一行一列
   */
  RC get_value(const Tuple &tuple, Value &value) const override;

  /**
   * @brief 尝试在没有 tuple 的情况下获取子查询的值
   * @details 用于 update 中的子查询，这时子查询不可能是关联子查询
   */
  RC try_get_value(Value &value) const override;

  /**
   * @brief 获取子查询的所有结果作为 Tuple（用于 IN/NOT IN）
   * @details 执行子查询并将所有结果封装到 ValueListTuple 中
   */
  RC get_tuple(const Tuple &outer_tuple, unique_ptr<ValueListTuple> &result_tuple) const;

  /**
   * @brief 检查子查询是否存在结果（用于 EXISTS/NOT EXISTS）
   * @details 执行子查询并检查是否至少有一行结果
   */
  RC check_exists(const Tuple &outer_tuple, bool &exists) const;

  /**
   * @brief 清空缓存的子查询结果
   * @details 用于在外部查询结束时清空非关联子查询的缓存
   */
  void clear_cache();

private:
  /**
   * @brief 执行子查询物理算子
   * @param outer_tuple 外层 tuple（用于关联子查询）
   */
  RC execute_subquery(const Tuple *outer_tuple) const;

  /**
   * @brief 判断子查询是否是关联子查询
   * @details 遍历子查询的所有表达式，检查是否引用了不在子查询 FROM 子句中的表
   * @param subquery_tables 子查询 FROM 子句中的表集合
   * @return true 表示是关联子查询，false 表示是非关联子查询
   */
  bool is_correlated_subquery(const unordered_set<Table *> &subquery_tables) const;

  /**
   * @brief 递归检查表达式是否引用了不在子查询 FROM 子句中的表
   * @param expr 要检查的表达式
   * @param subquery_tables 子查询 FROM 子句中的表集合
   * @return true 表示引用了外层表，false 表示没有引用
   */
  bool check_expression_references_outer_tables(const Expression *expr, const unordered_set<Table *> &subquery_tables) const;

private:
  unique_ptr<SelectStmt>       select_stmt_;        ///< 绑定后的 SELECT 语句
  unique_ptr<LogicalOperator>  logical_operator_;   ///< 子查询的逻辑算子
  unique_ptr<PhysicalOperator> physical_operator_;  ///< 子查询的物理算子

  bool         is_correlated_ = false;    ///< 是否为关联子查询
  
  // 缓存用于 get_value (标量子查询)
  mutable bool has_cached_value_ = false; ///< 是否已缓存 get_value 的结果
  mutable Value cached_value_;            ///< 缓存的值
  
  // 缓存用于 get_tuple (IN/NOT IN 子查询)
  mutable bool has_cached_tuple_ = false; ///< 是否已缓存 get_tuple 的结果
  mutable unique_ptr<ValueListTuple> cached_tuple_; ///< 缓存的 tuple
  
  // 缓存用于 check_exists (EXISTS/NOT EXISTS 子查询)
  mutable bool has_cached_exists_ = false; ///< 是否已缓存 check_exists 的结果
  mutable bool cached_exists_result_ = false; ///< 缓存的 exists 结果
};