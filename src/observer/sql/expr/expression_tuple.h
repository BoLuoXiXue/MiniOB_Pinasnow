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
// Created by Wangyunlai on 2024/5/31.
//

#pragma once

#include "common/lang/vector.h"
#include "sql/expr/tuple.h"
#include "common/value.h"
#include "common/sys/rc.h"

// 表示由表达式计算结果组成的元组，和 ProjectTuple 不同的只在于 tuple 指针是否可以为空。因此 ExpressionTuple 更通用一些，在 ProjectPhysicalOperator 中使用的就是该类。
template <typename ExprPointerType>
class ExpressionTuple : public Tuple
{
public:
  ExpressionTuple(const vector<ExprPointerType> &expressions) : expressions_(expressions) {}
  virtual ~ExpressionTuple() = default;

  TupleType tuple_type() const override { return TupleType::EXPRESSION; }

  void set_tuple(const Tuple *tuple) { child_tuple_ = tuple; }

  const Tuple *get_child_tuple() const { return child_tuple_; }

  void get_child_tuples(vector<Tuple *> &child_tuples) const override
  {
    if (child_tuple_ != nullptr) {
      child_tuples.push_back(const_cast<Tuple *>(child_tuple_));
    }
  }

  int cell_num() const override { return static_cast<int>(expressions_.size()); }

  RC cell_at(int index, Value &cell) const override
  {
    if (index < 0 || index >= cell_num()) {
      return RC::INVALID_ARGUMENT;
    }

    const ExprPointerType &expression = expressions_[index];
    // 最终调用相应的表达式的 get_value 方法获取值，而 field_expr 这种表达式的 get_value 是使用 tuple 的 find_cell 方法获取值的，需要 tuple 中含有 cellspec 信息
    return get_value(expression, cell);
  }

  RC spec_at(int index, TupleCellSpec &spec) const override
  {
    if (index < 0 || index >= cell_num()) {
      return RC::INVALID_ARGUMENT;
    }

    const ExprPointerType &expression = expressions_[index];
    const char *alias = expression->alias();
    // 使用表达式的 name 或 alias 构造 TupleCellSpec 返回，适配 view 的查询，使得 expression_tuple 能够正确转换为 valuelisttuple
    if(alias != nullptr && strlen(alias) > 0) {
      // 匹配查看 alias 是否是 viewname.fieldname 格式，若是则将 viewname 和 fieldname 拆开构造 TupleCellSpec
      // strchr 用于查找某字符在字符串中第一次出现的位置，若找到则返回该字符位置的指针，否则返回空指针
      const char *dot = strchr(alias, '.');
      if(dot != nullptr) {
        spec = TupleCellSpec(string(alias, dot - alias).c_str(), string(dot + 1).c_str(), alias);
      }
      else{
        spec = TupleCellSpec(alias);
      }
    }
    else{
      spec = TupleCellSpec(expression->name());
    }
    return RC::SUCCESS;
  }

  // 除了 tuple 调用子 tuple 的该函数，就只有两种表达式会调用 find_cell 方法，一种是 field_expr，另一种是 aggregate_expr
  RC find_cell(const TupleCellSpec &spec, Value &cell) const override
  {
    RC rc = RC::SUCCESS;
    if (child_tuple_ != nullptr) {
      rc = child_tuple_->find_cell(spec, cell);
      if (OB_SUCC(rc)) {
        return rc;
      }
    }

    // 对于无法在子 tuple 中找到的 cell，再在表达式列表中通过别名查找对应的表达式，然后通过表达式的 get_value 函数使用表达式的信息(name 或者 alias)来查找值，相当于换一层马甲在子 tuple 找值
    rc = RC::NOTFOUND;
    for (const ExprPointerType &expression : expressions_) {
      // 视图替换了表达式的 alias，这里先匹配 alias ，再匹配 name
      if (0 == strcmp(spec.alias(), expression->alias())) {
        rc = get_value(expression, cell);
        break;
      } else if (0 == strcmp(spec.alias(), expression->name())) {
        rc = get_value(expression, cell);
        break;
      }
    }

    return rc;
  }

private:
  RC get_value(const ExprPointerType &expression, Value &value) const
  {
    RC rc = RC::SUCCESS;
    if (child_tuple_ != nullptr) {
      rc = expression->get_value(*child_tuple_, value);
    } else {
      rc = expression->try_get_value(value);
    }
    return rc;
  }

private:
  const vector<ExprPointerType> &expressions_;
  // ProjectTuple 中该指针不能为空，否则出错。
  const Tuple                   *child_tuple_ = nullptr;
};
