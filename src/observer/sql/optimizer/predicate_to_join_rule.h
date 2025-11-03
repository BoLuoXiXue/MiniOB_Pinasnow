/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#pragma once

#include "common/lang/vector.h"
#include "common/lang/unordered_set.h"
#include "common/lang/string.h"
#include "sql/optimizer/rewrite_rule.h"

class JoinLogicalOperator;

/**
 * @brief 将一些谓词表达式下推到join中
 * @ingroup Rewriter
 */
class PredicateToJoinRewriter : public RewriteRule
{
public:
  PredicateToJoinRewriter()          = default;
  virtual ~PredicateToJoinRewriter() = default;

  RC rewrite(unique_ptr<LogicalOperator> &oper, bool &change_made) override;

private:
  /**
   * @brief 从表达式中提取可以下推到 join 的谓词
   * @param expr 待处理的表达式
   * @param join_exprs 可以下推到 join 的表达式列表
   */
  RC get_exprs_can_pushdown_to_join(unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &join_exprs);

  /**
   * @brief 递归地将谓词下推到合适的 join 层级
   * @param join_oper 当前的 join 算子
   * @param exprs 待下推的表达式列表（会被修改，移除已下推的表达式）
   * @param change_made 是否发生了改写
   */
  RC pushdown_to_join_recursive(
      JoinLogicalOperator *join_oper, vector<unique_ptr<Expression>> &exprs, bool &change_made);

  /**
   * @brief 检查表达式是否为空谓词
   */
  bool is_empty_predicate(unique_ptr<Expression> &expr);

  /**
   * @brief 收集逻辑算子树中的所有表名
   * @param oper 逻辑算子
   * @param tables 输出的表名集合
   */
  void collect_tables(LogicalOperator *oper, unordered_set<string> &tables);

  /**
   * @brief 收集表达式中涉及的所有表名
   * @param expr 表达式
   * @param tables 输出的表名集合
   */
  void collect_tables_from_expr(Expression *expr, unordered_set<string> &tables);
};