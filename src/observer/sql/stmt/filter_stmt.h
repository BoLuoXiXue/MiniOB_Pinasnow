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
// Created by Wangyunlai on 2022/5/22.
//

#pragma once

#include "common/lang/unordered_map.h"
#include "common/lang/vector.h"
#include "sql/expr/expression.h"
#include "sql/parser/parse_defs.h"
#include "sql/stmt/stmt.h"

class Db;
class Table;
class FieldMeta;
class BinderContext;

// 不再需要 FilterObj 结构体，直接使用 Expression 即可
// struct FilterObj
// {
//   bool  is_attr;
//   Field field;
//   Value value;

//   void init_attr(const Field &field)
//   {
//     is_attr     = true;
//     this->field = field;
//   }

//   void init_value(const Value &value)
//   {
//     is_attr     = false;
//     this->value = value;
//   }
// };

class FilterUnit
{
public:
  FilterUnit()  = default;
  ~FilterUnit() = default;

  void   set_comp(CompOp comp) { comp_ = comp; }
  CompOp comp() const { return comp_; }
  void set_conjunction(ConditionConjunction conj) { conjunction_ = conj; }
  ConditionConjunction conjunction() const { return conjunction_; }

  // 修改为使用表达式
  void set_left(unique_ptr<Expression> expr) { left_ = std::move(expr); }
  void set_right(unique_ptr<Expression> expr) { right_ = std::move(expr); }

  // 去除函数 const 限定，以便于后续修改表达式内容，目前在创建 group by 算子时遍历 having 子句表达式需要修改
  unique_ptr<Expression> &left() { return left_; }
  unique_ptr<Expression> &right() { return right_; }

private:
  CompOp                 comp_ = NO_OP;
  ConditionConjunction   conjunction_ = ConditionConjunction::NULLCONJ;
  unique_ptr<Expression> left_;   ///< 左表达式
  unique_ptr<Expression> right_;  ///< 右表达式
};

/**
 * @brief Filter/谓词/过滤语句
 * @ingroup Statement
 */
class FilterStmt
{
public:
  FilterStmt()  = default;
  virtual ~FilterStmt();

public:
// 去除函数 const 限定，以便于后续修改表达式内容，目前在创建 group by 算子时遍历 having 子句表达式需要修改
  vector<FilterUnit *> &filter_units() { return filter_units_; }
  ConditionConjunction conjunction() const { return conjunction_; }

public:
  // 尽管该函数内部使用 BinderContext 来进行表达式绑定，不需要 unordered_map 了，只需要 Table* 的 vector 即可，但为了避免修改接口，还是保持原样，通过遍历 unordered_map 获得 Table* 来构造 BinderContext。
  static RC create(Db *db, Table *default_table, vector<pair<RelationWithAlias, Table *>> *tables,
      const ConditionSqlNode *conditions, int condition_num, FilterStmt *&stmt, BinderContext *outer_context = nullptr, bool is_having = false);

  static RC create_filter_unit(Db *db, Table *default_table, vector<pair<RelationWithAlias, Table *>> *tables,
      const ConditionSqlNode &condition, FilterUnit *&filter_unit, BinderContext *outer_context = nullptr, bool is_having = false);

private:
  vector<FilterUnit *> filter_units_;  // 支持 AND 和 OR
  // 整个条件语句的连接类型，目前条件语句只支持全 and 或 全 or 连接
  ConditionConjunction conjunction_ = ConditionConjunction::AND;
};
