/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "sql/optimizer/predicate_to_join_rule.h"
#include "common/log/log.h"
#include "sql/expr/expression.h"
#include "sql/operator/logical_operator.h"
#include "sql/operator/join_logical_operator.h"
#include "sql/operator/table_get_logical_operator.h"
#include "sql/operator/view_get_logical_operator.h"
#include "storage/view/view.h"

RC PredicateToJoinRewriter::rewrite(unique_ptr<LogicalOperator> &oper, bool &change_made)
{
  RC rc = RC::SUCCESS;

  // 只处理 Predicate 算子
  if (oper->type() != LogicalOperatorType::PREDICATE) {
    return rc;
  }

  // Predicate 必须有且只有一个子算子
  if (oper->children().size() != 1) {
    return rc;
  }

  unique_ptr<LogicalOperator> &child_oper = oper->children().front();

  // 子算子必须是 Join 算子
  if (child_oper->type() != LogicalOperatorType::JOIN) {
    return rc;
  }

  auto join_oper = static_cast<JoinLogicalOperator *>(child_oper.get());

  // Join 算子必须有两个子算子（左表和右表）
  if (join_oper->children().size() != 2) {
    return rc;
  }

  // 获取 Predicate 算子的表达式
  vector<unique_ptr<Expression>> &predicate_exprs = oper->expressions();
  if (predicate_exprs.size() != 1) {
    return rc;
  }

  unique_ptr<Expression> &predicate_expr = predicate_exprs.front();

  // 提取可以下推到 join 的谓词
  vector<unique_ptr<Expression>> pushdown_exprs;
  rc = get_exprs_can_pushdown_to_join(predicate_expr, pushdown_exprs);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to get exprs can pushdown to join. rc=%s", strrc(rc));
    return rc;
  }

  // 如果没有表达式可以下推，直接返回
  if (pushdown_exprs.empty()) {
    return rc;
  }

  // 递归下推表达式到合适的 join 层级或 table_get
  rc = pushdown_to_join_recursive(join_oper, pushdown_exprs, change_made);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to pushdown predicates to join recursively. rc=%s", strrc(rc));
    return rc;
  }

  // 将无法下推的表达式重新添加回 predicate 表达式
  if (!pushdown_exprs.empty()) {
    // 如果不出错，不可能在 pushdown_exprs 中出现无法下推的表达式，因为这个向量中收集的都是可以下推的表达式，所以直接 ASSERT
    LOG_ERROR("there are still expressions that can be pushdown to join, which is unexpected");
    return RC::INTERNAL;
    // // 有表达式无法下推，需要保留在 Predicate 算子中
    // if (pushdown_exprs.size() == 1) {
    //   // 如果只有一个表达式，直接使用
    //   predicate_expr = std::move(pushdown_exprs[0]);
    // } else {
    //   // 如果有多个表达式，用 AND 连接
    //   auto conjunction_expr = make_unique<ConjunctionExpr>(ConjunctionExpr::Type::AND, std::move(pushdown_exprs));
    //   predicate_expr = std::move(conjunction_expr);
    // }
  } else {
    // 所有表达式都下推了，创建一个恒真表达式
    if (!predicate_expr || is_empty_predicate(predicate_expr)) {
      LOG_TRACE("all expressions of predicate operator were pushdown");
      Value value((bool)true);
      predicate_expr = make_unique<ValueExpr>(value);
    }
  }

  return rc;
}

RC PredicateToJoinRewriter::pushdown_to_join_recursive(
    JoinLogicalOperator *join_oper, vector<unique_ptr<Expression>> &exprs, bool &change_made)
{
  RC rc = RC::SUCCESS;

  if (!join_oper || exprs.empty()) {
    return rc;
  }

  // 收集当前 join 左右子树的表名
  unordered_set<string> left_tables;
  unordered_set<string> right_tables;
  collect_tables(join_oper->children()[0].get(), left_tables);
  collect_tables(join_oper->children()[1].get(), right_tables);

  // 分类表达式
  vector<unique_ptr<Expression>> current_level_exprs;  // 适合当前层级的 JOIN 条件
  vector<unique_ptr<Expression>> left_child_exprs;     // 只涉及左子树的表达式
  vector<unique_ptr<Expression>> right_child_exprs;    // 只涉及右子树的表达式
  vector<unique_ptr<Expression>> remaining_exprs;      // 无法下推的表达式

  for (auto &expr : exprs) {
    if (!expr) {
      continue;
    }

    if (expr->type() != ExprType::COMPARISON) {
      remaining_exprs.emplace_back(std::move(expr));
      continue;
    }

    ComparisonExpr *cmp_expr = static_cast<ComparisonExpr *>(expr.get());

    // 收集表达式涉及的表
    unordered_set<string> expr_tables;
    collect_tables_from_expr(cmp_expr, expr_tables);

    // 如果表达式不涉及任何表（常量比较），保留在上层
    if (expr_tables.empty()) {
      remaining_exprs.emplace_back(std::move(expr));
      continue;
    }

    // 判断表达式涉及的表属于哪个子树
    bool all_in_left  = true;
    bool all_in_right = true;
    bool has_left     = false;
    bool has_right    = false;

    for (const auto &table : expr_tables) {
      if (left_tables.find(table) != left_tables.end()) {
        has_left     = true;
        all_in_right = false;
      }
      if (right_tables.find(table) != right_tables.end()) {
        has_right   = true;
        all_in_left = false;
      }
    }

    // 根据涉及的表分类表达式
    if (has_left && has_right) {
      // 涉及两个子树，适合当前层级的 join 条件
      current_level_exprs.emplace_back(std::move(expr));
    } else if (all_in_left && !all_in_right) {
      // 只涉及左子树
      left_child_exprs.emplace_back(std::move(expr));
    } else if (all_in_right && !all_in_left) {
      // 只涉及右子树
      right_child_exprs.emplace_back(std::move(expr));
    } else {
      // 涉及的表不在当前 join 的任何子树中（不应该发生）
      LOG_WARN("expression involves tables not in current join subtrees");
      remaining_exprs.emplace_back(std::move(expr));
    }
  }

  // 将适合当前层级的表达式添加到当前 join 算子
  for (auto &expr : current_level_exprs) {
    join_oper->add_join_predicate(std::move(expr));
    change_made = true;
  }

  // 处理左子树
  if (!left_child_exprs.empty()) {
    LogicalOperator *left_child = join_oper->children()[0].get();

    if (left_child->type() == LogicalOperatorType::JOIN) {
      // 左子树是 JOIN，递归下推
      auto left_join = static_cast<JoinLogicalOperator *>(left_child);
      rc             = pushdown_to_join_recursive(left_join, left_child_exprs, change_made);
      if (rc != RC::SUCCESS) {
        LOG_WARN("failed to pushdown to left join child. rc=%s", strrc(rc));
        return rc;
      }
      // 如果还有表达式没下推，那就 ASSERT，不应该出现这种情况
      ASSERT(left_child_exprs.empty(), "there are still expressions that can be pushdown to left join, which is unexpected");
      // 放回 remaining_exprs
      // for (auto &expr : left_child_exprs) {
      //   if (expr) {
      //     remaining_exprs.emplace_back(std::move(expr));
      //   }
      // }
    } else if (left_child->type() == LogicalOperatorType::TABLE_GET) {
      // 左子树是 TABLE_GET，直接下推到 TABLE_GET
      auto table_get = static_cast<TableGetLogicalOperator *>(left_child);
      for (auto &expr : left_child_exprs) {
        table_get->predicates().emplace_back(std::move(expr));
        change_made = true;
      }
    } else if (left_child->type() == LogicalOperatorType::VIEW_GET) {
      // 左子树是 VIEW_GET，直接下推到 VIEW_GET
      auto view_get = static_cast<ViewGetLogicalOperator *>(left_child);
      for (auto &expr : left_child_exprs) {
        view_get->predicates().emplace_back(std::move(expr));
        change_made = true;
      }
    } else {
      ASSERT(left_child_exprs.empty(), "there are still expressions that can be pushdown to left child, which is unexpected");
      // // 其他类型的算子，无法下推，保留
      // for (auto &expr : left_child_exprs) {
      //   remaining_exprs.emplace_back(std::move(expr));
      // }
    }
  }

  // 处理右子树
  if (!right_child_exprs.empty()) {
    LogicalOperator *right_child = join_oper->children()[1].get();

    if (right_child->type() == LogicalOperatorType::JOIN) {
      // 右子树是 JOIN，递归下推
      auto right_join = static_cast<JoinLogicalOperator *>(right_child);
      rc              = pushdown_to_join_recursive(right_join, right_child_exprs, change_made);
      if (rc != RC::SUCCESS) {
        LOG_WARN("failed to pushdown to right join child. rc=%s", strrc(rc));
        return rc;
      }
      // 如果还有表达式没下推，那就 ASSERT，不应该出现这种情况
      ASSERT(right_child_exprs.empty(), "there are still expressions that can be pushdown to right join, which is unexpected");
      // 放回 remaining_exprs
      // for (auto &expr : right_child_exprs) {
      //   if (expr) {
      //     remaining_exprs.emplace_back(std::move(expr));
      //   }
      // }
    } else if (right_child->type() == LogicalOperatorType::TABLE_GET) {
      // 右子树是 TABLE_GET，直接下推到 TABLE_GET
      auto table_get = static_cast<TableGetLogicalOperator *>(right_child);
      for (auto &expr : right_child_exprs) {
        table_get->predicates().emplace_back(std::move(expr));
        change_made = true;
      }
    } else if (right_child->type() == LogicalOperatorType::VIEW_GET) {
      // 右子树是 VIEW_GET，直接下推到 VIEW_GET
      auto view_get = static_cast<ViewGetLogicalOperator *>(right_child);
      for (auto &expr : right_child_exprs) {
        view_get->predicates().emplace_back(std::move(expr));
        change_made = true;
      }
    } else {
      ASSERT(right_child_exprs.empty(), "there are still expressions that can be pushdown to right child, which is unexpected");
      // 其他类型的算子，无法下推，保留
      // for (auto &expr : right_child_exprs) {
      //   remaining_exprs.emplace_back(std::move(expr));
      // }
    }
  }

  // 将无法下推的表达式放回原列表
  exprs = std::move(remaining_exprs);

  return rc;
}

RC PredicateToJoinRewriter::get_exprs_can_pushdown_to_join(
    unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &join_exprs)
{
  RC rc = RC::SUCCESS;

  if (!expr) {
    return rc;
  }

  if (expr->type() == ExprType::CONJUNCTION) {
    ConjunctionExpr *conjunction_expr = static_cast<ConjunctionExpr *>(expr.get());

    // 暂时只处理 AND 连接的表达式
    if (conjunction_expr->conjunction_type() == ConjunctionExpr::Type::OR) {
      return rc;
    }

    vector<unique_ptr<Expression>> &child_exprs = conjunction_expr->children();
    for (auto iter = child_exprs.begin(); iter != child_exprs.end();) {
      rc = get_exprs_can_pushdown_to_join(*iter, join_exprs);
      if (rc != RC::SUCCESS) {
        LOG_WARN("failed to get pushdown expressions. rc=%s", strrc(rc));
        return rc;
      }

      // 如果表达式被移除（下推），从子表达式列表中删除
      if (!*iter) {
        iter = child_exprs.erase(iter);
      } else {
        ++iter;
      }
    }
  } else if (expr->type() == ExprType::COMPARISON) {
    ComparisonExpr *cmp_expr = static_cast<ComparisonExpr *>(expr.get());

    // 检查是否包含子查询（如果包含子查询，不下推）
    bool has_subquery = false;
    if (cmp_expr->left() && cmp_expr->left()->type() == ExprType::SUBQUERY) {
      has_subquery = true;
    }
    if (cmp_expr->right() && cmp_expr->right()->type() == ExprType::SUBQUERY) {
      has_subquery = true;
    }

    // 如果不包含子查询，可以尝试下推
    if (!has_subquery) {
      join_exprs.emplace_back(std::move(expr));
    }
  }

  return rc;
}

void PredicateToJoinRewriter::collect_tables(LogicalOperator *oper, unordered_set<string> &tables)
{
  if (!oper) {
    return;
  }

  if (oper->type() == LogicalOperatorType::TABLE_GET) {
    auto table_get = static_cast<TableGetLogicalOperator *>(oper);
    if(table_get->table_alias().empty()) {
      tables.insert(table_get->table()->name());
    }
    else {
      tables.insert(table_get->table_alias());
    }
    return;
  }

  if (oper->type() == LogicalOperatorType::VIEW_GET) {
    auto view_get = static_cast<ViewGetLogicalOperator *>(oper);
    tables.insert(view_get->view()->name());
    return;
  }

  // 递归收集子算子的表
  for (auto &child : oper->children()) {
    collect_tables(child.get(), tables);
  }
}

void PredicateToJoinRewriter::collect_tables_from_expr(Expression *expr, unordered_set<string> &tables)
{
  if (!expr) {
    return;
  }

  if (expr->type() == ExprType::FIELD) {
    FieldExpr *field_expr = static_cast<FieldExpr *>(expr);
    tables.insert(field_expr->table_name());
    return;
  }

  // 递归处理复合表达式
  if (expr->type() == ExprType::COMPARISON) {
    ComparisonExpr *cmp_expr = static_cast<ComparisonExpr *>(expr);
    collect_tables_from_expr(cmp_expr->left().get(), tables);
    collect_tables_from_expr(cmp_expr->right().get(), tables);
  } else if (expr->type() == ExprType::CONJUNCTION) {
    ConjunctionExpr *conj_expr = static_cast<ConjunctionExpr *>(expr);
    for (auto &child : conj_expr->children()) {
      collect_tables_from_expr(child.get(), tables);
    }
  } else if (expr->type() == ExprType::ARITHMETIC) {
    ArithmeticExpr *arith_expr = static_cast<ArithmeticExpr *>(expr);
    collect_tables_from_expr(arith_expr->left().get(), tables);
    if (arith_expr->right()) {
      collect_tables_from_expr(arith_expr->right().get(), tables);
    }
  } else if (expr->type() == ExprType::CAST) {
    CastExpr *cast_expr = static_cast<CastExpr *>(expr);
    collect_tables_from_expr(cast_expr->child().get(), tables);
  } else if (expr->type() == ExprType::AGGREGATION) {
    AggregateExpr *agg_expr = static_cast<AggregateExpr *>(expr);
    collect_tables_from_expr(agg_expr->child().get(), tables);
  } else if (expr->type() == ExprType::FUNCTION){
    FunctionExpr *func_expr = static_cast<FunctionExpr *>(expr);
    collect_tables_from_expr(func_expr->child().get(), tables);
  }
}

bool PredicateToJoinRewriter::is_empty_predicate(unique_ptr<Expression> &expr)
{
  if (!expr) {
    return true;
  }

  if (expr->type() == ExprType::CONJUNCTION) {
    ConjunctionExpr *conjunction_expr = static_cast<ConjunctionExpr *>(expr.get());
    return conjunction_expr->children().empty();
  }

  return false;
}