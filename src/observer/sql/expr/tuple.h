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
// Created by Wangyunlai on 2021/5/14.
//

#pragma once

#include "common/log/log.h"
#include "common/type/lob_ref.h"
#include "common/lang/vector.h"
#include "storage/record/lob_handler.h"
#include "sql/expr/expression.h"
#include "sql/expr/tuple_cell.h"
#include "sql/parser/parse.h"
#include "common/value.h"
#include "storage/record/record.h"
#include "common/lang/bitmap.h"
#include "sql/expr/expr_match_against.h"

class Table;
class RowTuple;
class ProjectTuple;
class JoinedTuple;

/**
 * @brief 元组类型枚举
 * @ingroup Tuple
 */
enum class TupleType
{
  ROW,          ///< 行元组，对应表中的一行记录
  PROJECT,      ///< 投影元组，对字段进行投影
  VALUE_LIST,   ///< 值列表元组，常量值组成
  JOINED,       ///< 连接元组，两个元组的逻辑拼接
  COMPOSITE,     ///< 组合元组，由多个子元组组成
  EXPRESSION,     ///< 表达式元组，由表达式计算结果组成
  FULLTEXT_SCAN ///< 全文检索元组，包含匹配得分
};

/**
 * @defgroup Tuple
 * @brief Tuple 元组，表示一行数据，当前返回客户端时使用
 * @details
 * tuple是一种可以嵌套的数据结构。
 * 比如select t1.a+t2.b from t1, t2;
 * 需要使用下面的结构表示：
 * @code {.cpp}
 *  Project(t1.a+t2.b)
 *        |
 *      Joined
 *      /     \
 *   Row(t1) Row(t2)
 * @endcode
 * TODO 一个类拆分成一个文件，并放到单独的目录中
 */

/**
 * @brief 元组的结构（模式），描述一个元组由哪些 TupleCellSpec（单元格） 组成，即包含哪些字段
 * @ingroup Tuple
 */
class TupleSchema
{
public:
  void append_cell(const TupleCellSpec &cell) { cells_.push_back(cell); }
  void append_cell(const char *table, const char *field) { append_cell(TupleCellSpec(table, field)); }
  void append_cell(const char *alias) { append_cell(TupleCellSpec(alias)); }
  int  cell_num() const { return static_cast<int>(cells_.size()); }

  const TupleCellSpec &cell_at(int i) const { return cells_[i]; }

private:
  vector<TupleCellSpec> cells_;
};

/**
 * @brief 元组的抽象描述
 * @ingroup Tuple
 */
class Tuple
{
public:
  Tuple()          = default;
  virtual ~Tuple() = default;

  /**
   * @brief 获取元组类型
   */
  virtual TupleType tuple_type() const = 0;

  /**
   * @brief 获取子 tuple(如果有)
   * @details 对于复合 tuple(如 ProjectTuple、JoinedTuple)返回子 tuple,
   *          对于简单 tuple(如 RowTuple)返回 nullptr
   */
  virtual void get_child_tuples(vector<Tuple *> &child_tuples) const { }

  /**
   * @brief 获取元组中的Cell的个数
   * @details 个数应该与tuple_schema一致
   */
  virtual int cell_num() const = 0;

  /**
   * @brief 获取指定位置的Cell的值
   *
   * @param index 位置
   * @param[out] cell  返回的Cell
   */
  virtual RC cell_at(int index, Value &cell) const = 0;

  /**
   * @brief 获取指定位置的Cell的信息，即字段信息
   *
   * @param index 位置
   * @param[out] spec 返回的Cell描述信息
   */
  virtual RC spec_at(int index, TupleCellSpec &spec) const = 0;

  /**
   * @brief 根据cell的描述，获取cell的值
   *
   * @param spec cell的描述
   * @param[out] cell 返回的cell
   */
  virtual RC find_cell(const TupleCellSpec &spec, Value &cell) const = 0;

  virtual string to_string() const
  {
    string    str;
    const int cell_num = this->cell_num();
    for (int i = 0; i < cell_num - 1; i++) {
      Value cell;
      cell_at(i, cell);
      str += cell.to_string();
      str += ", ";
    }

    if (cell_num > 0) {
      Value cell;
      cell_at(cell_num - 1, cell);
      str += cell.to_string();
    }
    return str;
  }

  /**
   * @brief 比较两个tuple的值
   * @param other 另一个tuple
   * @param result 比较结果，-1表示小于，0表示等于，1表示大于
   * @return RC
   */
  virtual RC compare(const Tuple &other, int &result) const
  {
    RC rc = RC::SUCCESS;

    const int this_cell_num  = this->cell_num();
    const int other_cell_num = other.cell_num();
    // 先比较cell数量，数量少的为小于数量多的
    if (this_cell_num < other_cell_num) {
      result = -1;
      return rc;
    }
    if (this_cell_num > other_cell_num) {
      result = 1;
      return rc;
    }

    Value this_value;
    Value other_value;
    // 数量相等，逐个比较cell的值，直到某个cell不等为止，设置其比较结果
    for (int i = 0; i < this_cell_num; i++) {
      rc = this->cell_at(i, this_value);
      if (OB_FAIL(rc)) {
        return rc;
      }

      rc = other.cell_at(i, other_value);
      if (OB_FAIL(rc)) {
        return rc;
      }

      result = this_value.compare(other_value);
      if (0 != result) {
        return rc;
      }
    }

    result = 0;
    return rc;
  }

  /**
   * @brief 从 tuple 中递归查找指定表的 RowTuple
   * @param tuple 待查找的 tuple
   * @param table 目标表
   * @return 找到的 RowTuple 指针，如果未找到返回 nullptr
   * @details 递归遍历 ProjectTuple、JoinedTuple 等复合 tuple，找到对应表的 RowTuple
   */
  static RowTuple *find_row_tuple(Tuple *tuple, const Table *table);
};

/**
 * @brief 一行数据的元组，把存储层的Record封装成Tuple，是数据从存储层进入执行引擎的桥梁，在 TableScanOperator 和 IndexScanOperator 中使用
 * @ingroup Tuple
 * @details 直接就是获取表中的一条记录
 */
class RowTuple : public Tuple
{
public:
  RowTuple() = default;
  virtual ~RowTuple()
  {
    for (FieldExpr *spec : speces_) {
      delete spec;
    }
    speces_.clear();
  }

  TupleType tuple_type() const override { return TupleType::ROW; }

  // 在 TableScanOperator 或 IndexScanOperator 中设置 Record
  void set_record(Record *record) { this->record_ = record; }

  void set_schema(const Table *table, const vector<FieldMeta> *fields, const char* table_alias = nullptr)
  {
    table_ = table;
    table_name_ = (table_alias != nullptr) ? string(table_alias) : string(table->name());
    lob_handler_ = (table != nullptr) ? table->lob_handler() : nullptr;
    // fix:join当中会多次调用右表的open,open当中会调用set_scheme，从而导致tuple当中会存储
    // 很多无意义的field和value，因此需要先clear掉
    for (FieldExpr *spec : speces_) {
      delete spec;
    }
    this->speces_.clear();
    this->speces_.reserve(fields->size());
    // 值得注意的是，fields 向量包含了所有字段，包括系统字段和用户字段，那么 speces_ 也会包含所有字段
    for (const FieldMeta &field : *fields) {
      speces_.push_back(new FieldExpr(table, &field));
    }
  }

  int cell_num() const override { return speces_.size(); }

  RC cell_at(int index, Value &cell) const override
  {
    if (index < 0 || index >= static_cast<int>(speces_.size())) {
      LOG_WARN("invalid argument. index=%d", index);
      return RC::INVALID_ARGUMENT;
    }

    // 获取字段的元数据，根据元数据从record中取出对应的数据
    FieldExpr       *field_expr = speces_[index];
    const FieldMeta *field_meta = field_expr->field().meta();

    // 由于空值位图默认0值，所以这个判断可以省略，就算字段不允许为空，也不会影响结果
    if(field_meta->nullable()) {
      // 使用“用户字段数”，而不是“总字段数”，以匹配 db.cpp 中的写入逻辑
      int user_field_num = table_->table_meta().field_num() - table_->table_meta().sys_field_num();
      common::Bitmap   null_bitmap(const_cast<char *>(this->record_->data()), user_field_num);
      
      int field_id_to_check = field_meta->field_id();
      bool is_null = null_bitmap.get_bit(field_id_to_check);

      LOG_INFO("cell_at: Checking field '%s' (field_id=%d). Bitmap size=%d. get_bit(%d) returned: %s", 
               field_meta->name(), field_id_to_check, user_field_num, field_id_to_check, is_null ? "true" : "false");

      if (is_null) {
        // 该字段为 NULL
        cell.set_null();
        return RC::SUCCESS;
      }
    }

    cell.reset();
    const char *field_data = this->record_->data() + field_meta->offset();

    // 缺陷: 原始代码 没有 'else' 块, 导致 TEXTS 类型穿透
    //       并错误执行了 cell.set_data, 导致崩溃。
    // 修复: 将 LOB 和非 LOB 逻辑用 if-else 隔离。
    
    if (field_meta->type() == AttrType::TEXTS) {
      // [新逻辑]: 仅用于 TEXTS
      if (lob_handler_ == nullptr) {
        LOG_WARN("lob handler is not initialized when reading text field. table=%s",
            table_ != nullptr ? table_->name() : "unknown");
        return RC::INTERNAL;
      }

      const LobRef &lob_ref = *reinterpret_cast<const LobRef *>(field_data);
      if (!lob_ref_valid(lob_ref) || lob_ref.length == 0) {
        cell.set_text("", 0); 
        return RC::SUCCESS;
      }

      if (lob_ref.length > TEXT_MAX_LENGTH) {
        LOG_WARN("text lob length is invalid. length=%u", lob_ref.length);
        return RC::INTERNAL;
      }

      vector<char> buffer;
      buffer.resize(lob_ref.length);
      
      RC rc = lob_handler_->get_data(lob_ref.offset, lob_ref.length, buffer.data());
      if (rc != RC::SUCCESS) {
        LOG_WARN("failed to read lob data. offset=%ld length=%u rc=%d", lob_ref.offset, lob_ref.length, rc);
        return rc;
      }

      cell.set_text(buffer.data(), static_cast<int>(buffer.size()));
      return RC::SUCCESS;
    
    } else { 
      // 所有其他数据类型 (int, char, float...) 
      cell.set_type(field_meta->type());
      cell.set_data(const_cast<char *>(field_data), field_meta->len());
      return RC::SUCCESS;

    }
  }

  RC spec_at(int index, TupleCellSpec &spec) const override
  {
    const FieldExpr *field_expr = speces_[index];
    // 使用 table_name_，以支持表别名
    spec = TupleCellSpec(table_name_.c_str(), field_expr->field_name());
    return RC::SUCCESS;
  }

  RC find_cell(const TupleCellSpec &spec, Value &cell) const override
  {
    const char *table_name = spec.table_name();
    const char *field_name = spec.field_name();
    if (0 != strcmp(table_name, table_name_.c_str())) {
      return RC::NOTFOUND;
    }

    for (size_t i = 0; i < speces_.size(); ++i) {
      const FieldExpr *field_expr = speces_[i];
      const Field     &field      = field_expr->field();
      if (0 == strcmp(field_name, field.field_name())) {
        return cell_at(i, cell);
      }
    }
    return RC::NOTFOUND;
  }

#if 0
  RC cell_spec_at(int index, const TupleCellSpec *&spec) const override
  {
    if (index < 0 || index >= static_cast<int>(speces_.size())) {
      LOG_WARN("invalid argument. index=%d", index);
      return RC::INVALID_ARGUMENT;
    }
    spec = speces_[index];
    return RC::SUCCESS;
  }
#endif

  Record &record() { return *record_; }

  const Record &record() const { return *record_; }

  const Table *table() const { return table_; }

private:
  Record             *record_      = nullptr;
  const Table        *table_       = nullptr;
  LobFileHandler     *lob_handler_ = nullptr;
  // 字段元数据以表达式的形式存储，方便后续扩展
  vector<FieldExpr *> speces_;
  string table_name_;  // 表名或者表别名
};

/**
 * @brief 从一行数据中，选择部分字段组成的元组，也就是投影操作
 * @ingroup Tuple
 * @details 一般在select语句中使用。
 * 投影也可以是很复杂的操作，比如某些字段需要做类型转换、重命名、表达式运算、函数计算等。
 */
class ProjectTuple : public Tuple
{
public:
  ProjectTuple()          = default;
  virtual ~ProjectTuple() = default;

  TupleType tuple_type() const override { return TupleType::PROJECT; }

  void set_expressions(vector<unique_ptr<Expression>> &&expressions) { expressions_ = std::move(expressions); }

  auto get_expressions() const -> const vector<unique_ptr<Expression>> & { return expressions_; }

  void set_tuple(Tuple *tuple) { this->tuple_ = tuple; }

  Tuple *get_child_tuple() const { return tuple_; }

  void get_child_tuples(vector<Tuple *> &child_tuples) const override
  {
    if (tuple_ != nullptr) {
      child_tuples.push_back(tuple_);
    }
  }

  int cell_num() const override { return static_cast<int>(expressions_.size()); }

  RC cell_at(int index, Value &cell) const override
  {
    if (index < 0 || index >= cell_num()) {
      return RC::INTERNAL;
    }
    if (tuple_ == nullptr) {
      return RC::INTERNAL;
    }

    Expression *expr = expressions_[index].get();
    return expr->get_value(*tuple_, cell);
  }

  RC spec_at(int index, TupleCellSpec &spec) const override
  {
    // 以表达式的 name （也就是语法解析时用户输入的内容）赋值给 spec 中的 alias，table_name 和 field_name 为空
    spec = TupleCellSpec(expressions_[index]->name());
    return RC::SUCCESS;
  }

  RC find_cell(const TupleCellSpec &spec, Value &cell) const override { return tuple_->find_cell(spec, cell); }

#if 0
  RC cell_spec_at(int index, const TupleCellSpec *&spec) const override
  {
    if (index < 0 || index >= static_cast<int>(speces_.size())) {
      return RC::NOTFOUND;
    }
    spec = speces_[index];
    return RC::SUCCESS;
  }
#endif
private:
  vector<unique_ptr<Expression>> expressions_;
  //  指向其下游的输入元组，表达式的计算需要依赖该元组提供的数据。
  // 若为空则不能调用 cell_at 和 find_cell 函数，即不能获取值，比 expression_tuple 多了这个限制。
  Tuple                         *tuple_ = nullptr;
};

/**
 * @brief 一些常量值组成的Tuple，主要用于查询中的常量表达式，以及聚合函数的结果存储
 * @ingroup Tuple
 * TODO 使用单独文件
 */
class ValueListTuple : public Tuple
{
public:
  ValueListTuple()          = default;
  virtual ~ValueListTuple() = default;

  TupleType tuple_type() const override { return TupleType::VALUE_LIST; }

  void set_names(const vector<TupleCellSpec> &specs) { specs_ = specs; }
  void set_cells(const vector<Value> &cells) { cells_ = cells; }

  virtual int cell_num() const override { return static_cast<int>(cells_.size()); }

  virtual RC cell_at(int index, Value &cell) const override
  {
    if (index < 0 || index >= cell_num()) {
      return RC::NOTFOUND;
    }

    cell = cells_[index];
    return RC::SUCCESS;
  }

  RC spec_at(int index, TupleCellSpec &spec) const override
  {
    if (index < 0 || index >= cell_num()) {
      return RC::NOTFOUND;
    }

    spec = specs_[index];
    return RC::SUCCESS;
  }

  virtual RC find_cell(const TupleCellSpec &spec, Value &cell) const override
  {
    ASSERT(cells_.size() == specs_.size(), "cells_.size()=%d, specs_.size()=%d", cells_.size(), specs_.size());
    const int size = static_cast<int>(specs_.size());
    for (int i = 0; i < size; i++) {
      if (specs_[i].equals(spec)) {
        cell = cells_[i];
        return RC::SUCCESS;
      }
    }
    return RC::NOTFOUND;
  }

  // 从一个Tuple拷贝数据到ValueListTuple中
  static RC make(const Tuple &tuple, ValueListTuple &value_list)
  {
    const int cell_num = tuple.cell_num();
    for (int i = 0; i < cell_num; i++) {
      Value cell;
      RC    rc = tuple.cell_at(i, cell);
      if (OB_FAIL(rc)) {
        return rc;
      }

      TupleCellSpec spec;
      rc = tuple.spec_at(i, spec);
      if (OB_FAIL(rc)) {
        return rc;
      }

      value_list.cells_.push_back(cell);
      value_list.specs_.push_back(spec);
    }
    return RC::SUCCESS;
  }

private:
  vector<Value>         cells_;
  vector<TupleCellSpec> specs_;
};

/**
 * @brief 不存储元组，只是将左右两个元组逻辑上按照左 tuple 在前，右 tuple 在后的顺序拼接，成员函数 cell_at, spec_at, find_cell 会根据索引从逻辑上拼接的两个元组中获取对应的值
 * @ingroup Tuple
 * @details 在join算子中使用
 * TODO replace with composite tuple
 */
class JoinedTuple : public Tuple
{
public:
  JoinedTuple()          = default;
  virtual ~JoinedTuple() = default;

  TupleType tuple_type() const override { return TupleType::JOINED; }

  void set_left(Tuple *left) { left_ = left; }
  void set_right(Tuple *right) { right_ = right; }
  Tuple *left() const { return left_; }
  Tuple *right() const { return right_; }

  void get_child_tuples(vector<Tuple *> &child_tuples) const override
  {
    if (left_ != nullptr) {
      child_tuples.push_back(left_);
    }
    if (right_ != nullptr) {
      child_tuples.push_back(right_);
    }
  }

  int cell_num() const override { return left_->cell_num() + right_->cell_num(); }

  RC cell_at(int index, Value &value) const override
  {
    const int left_cell_num = left_->cell_num();
    if (index >= 0 && index < left_cell_num) {
      return left_->cell_at(index, value);
    }

    if (index >= left_cell_num && index < left_cell_num + right_->cell_num()) {
      return right_->cell_at(index - left_cell_num, value);
    }

    return RC::NOTFOUND;
  }

  RC spec_at(int index, TupleCellSpec &spec) const override
  {
    const int left_cell_num = left_->cell_num();
    if (index >= 0 && index < left_cell_num) {
      return left_->spec_at(index, spec);
    }

    if (index >= left_cell_num && index < left_cell_num + right_->cell_num()) {
      return right_->spec_at(index - left_cell_num, spec);
    }

    return RC::NOTFOUND;
  }

  RC find_cell(const TupleCellSpec &spec, Value &value) const override
  {
    RC rc = left_->find_cell(spec, value);
    if (rc == RC::SUCCESS || rc != RC::NOTFOUND) {
      return rc;
    }

    return right_->find_cell(spec, value);
  }

private:
  Tuple *left_  = nullptr;
  Tuple *right_ = nullptr;
};

/**
 * @brief 从 tuple 中递归查找指定表的 RowTuple 的实现
 */
inline RowTuple *Tuple::find_row_tuple(Tuple *tuple, const Table *table)
{
  if (tuple == nullptr || table == nullptr) {
    return nullptr;
  }

  // 如果是 RowTuple,检查是否匹配目标表
  if (tuple->tuple_type() == TupleType::ROW) {
    RowTuple *row_tuple = static_cast<RowTuple *>(tuple);
    if (row_tuple->table() == table) {
      return row_tuple;
    }
    return nullptr;
  }

  // 对于其他类型的 tuple,递归查找其子 tuple
  // 使用这样一个纯虚函数来获得子 tuple 列表，而不是通过类型解析来获得，避免了解析新类型时需要修改此处的代码，也避免了解析 expression_tuple 这样的模板类时需要确定其模板参数
  vector<Tuple *> child_tuples;
  tuple->get_child_tuples(child_tuples);
  
  for (Tuple *child : child_tuples) {
    RowTuple *result = find_row_tuple(child, table);
    if (result != nullptr) {
      return result;
    }
  }

  // 未找到
  return nullptr;
}

/**
 * @brief 全文索引扫描返回的元组
 * @ingroup Tuple
 * @details
 * 包装一个 RowTuple (用于原始记录数据)
 * 并附加一个 Value (用于 BM25 分数)
 */
class FullTextScanTuple : public Tuple
{
public:
    FullTextScanTuple() : score_val_(0.0f) {}
    ~FullTextScanTuple() = default;

    TupleType tuple_type() const override { return TupleType::FULLTEXT_SCAN; }

    void set_schema(const Table *table, const vector<FieldMeta> *fields)
    {
        row_tuple_.set_schema(table, fields);
    }

    void set_record_and_score(Record *record, const Value& score)
    {
        row_tuple_.set_record(record);
        score_val_ = score;
    }

    void get_child_tuples(vector<Tuple *> &child_tuples) const override
    {
      // FullTextScanTuple 包装了 RowTuple，但我们不将其暴露为子 tuple
      // 因为它是内部实现细节
    }

    int cell_num() const override {
        // 原始列 + 1 (score)
        return row_tuple_.cell_num() + 1;
    }

    RC cell_at(int index, Value &cell) const override
    {
        if (index < 0) return RC::INVALID_ARGUMENT;
        if (index < row_tuple_.cell_num()) {
            return row_tuple_.cell_at(index, cell); //
        }
        if (index == row_tuple_.cell_num()) {
            cell = score_val_;
            return RC::SUCCESS;
        }
        return RC::INVALID_ARGUMENT;
    }

    RC spec_at(int index, TupleCellSpec &spec) const override
    {
        if (index < 0) return RC::INVALID_ARGUMENT;
        if (index < row_tuple_.cell_num()) {
            return row_tuple_.spec_at(index, spec); //
        }
        if (index == row_tuple_.cell_num()) {
            spec = TupleCellSpec(FTS_SCORE_ALIAS_NAME); //
            return RC::SUCCESS;
        }
        return RC::INVALID_ARGUMENT;
    }

    RC find_cell(const TupleCellSpec &spec, Value &cell) const override
    {
        // 优先查找 "score"
        if (strcmp(spec.alias(), FTS_SCORE_ALIAS_NAME) == 0) {
            cell = score_val_;
            return RC::SUCCESS;
        }
        // 否则，在原始记录中查找
        return row_tuple_.find_cell(spec, cell); //
    }

private:
    RowTuple row_tuple_; // 包装 RowTuple 以重用其逻辑
    Value    score_val_; // 存储 BM25 分数
};
