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
// Created by Wangyunlai on 2022/12/14.
//

#include "common/log/log.h"
#include "sql/expr/expression.h"
#include "session/session.h"
#include "sql/operator/aggregate_vec_physical_operator.h"
#include "sql/operator/calc_logical_operator.h"
#include "sql/operator/calc_physical_operator.h"
#include "sql/operator/delete_logical_operator.h"
#include "sql/operator/delete_physical_operator.h"
#include "sql/operator/explain_logical_operator.h"
#include "sql/operator/explain_physical_operator.h"
#include "sql/operator/expr_vec_physical_operator.h"
#include "sql/operator/group_by_vec_physical_operator.h"
#include "sql/operator/hash_join_physical_operator.h"
#include "sql/operator/index_scan_physical_operator.h"
#include "sql/operator/full_text_index_scan_operator.h"
#include "sql/operator/insert_logical_operator.h"
#include "sql/operator/insert_physical_operator.h"
#include "sql/operator/update_logical_operator.h" // <-- 新增
#include "sql/operator/update_physical_operator.h" // <-- 新增
#include "sql/operator/join_logical_operator.h"
#include "sql/operator/nested_loop_join_physical_operator.h"
#include "sql/operator/predicate_logical_operator.h"
#include "sql/operator/predicate_physical_operator.h"
#include "sql/operator/project_logical_operator.h"
#include "sql/operator/project_physical_operator.h"
#include "sql/operator/project_vec_physical_operator.h"
#include "sql/operator/table_get_logical_operator.h"
#include "sql/operator/table_scan_physical_operator.h"
#include "sql/operator/view_get_logical_operator.h"
#include "sql/operator/view_scan_physical_operator.h"
#include "sql/operator/group_by_logical_operator.h"
#include "sql/operator/group_by_physical_operator.h"
#include "sql/operator/hash_group_by_physical_operator.h"
#include "sql/operator/scalar_group_by_physical_operator.h"
#include "sql/operator/order_by_logical_operator.h"
#include "sql/operator/order_by_physical_operator.h"
#include "sql/operator/limit_logical_operator.h"
#include "sql/operator/limit_physical_operator.h"
#include "sql/operator/table_scan_vec_physical_operator.h"
#include "sql/operator/union_logical_operator.h"
#include "sql/operator/union_physical_operator.h"
#include "sql/optimizer/physical_plan_generator.h"
#include "sql/operator/hash_join_physical_operator.h"

using namespace std;

RC PhysicalPlanGenerator::create(LogicalOperator &logical_operator, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  RC rc = RC::SUCCESS;

  switch (logical_operator.type()) {
    case LogicalOperatorType::CALC: {
      return create_plan(static_cast<CalcLogicalOperator &>(logical_operator), oper, session);
    } break;

    case LogicalOperatorType::TABLE_GET: {
      return create_plan(static_cast<TableGetLogicalOperator &>(logical_operator), oper, session);
    } break;

    case LogicalOperatorType::VIEW_GET: {
      return create_plan(static_cast<ViewGetLogicalOperator &>(logical_operator), oper, session);
    } break;

    case LogicalOperatorType::PREDICATE: {
      return create_plan(static_cast<PredicateLogicalOperator &>(logical_operator), oper, session);
    } break;

    case LogicalOperatorType::PROJECTION: {
      return create_plan(static_cast<ProjectLogicalOperator &>(logical_operator), oper, session);
    } break;

    case LogicalOperatorType::INSERT: {
      return create_plan(static_cast<InsertLogicalOperator &>(logical_operator), oper, session);
    } break;

    case LogicalOperatorType::DELETE: {
      return create_plan(static_cast<DeleteLogicalOperator &>(logical_operator), oper, session);
    } break;

    case LogicalOperatorType::UPDATE: {
      return create_plan(static_cast<UpdateLogicalOperator &>(logical_operator), oper, session);
    } break;

    case LogicalOperatorType::EXPLAIN: {
      return create_plan(static_cast<ExplainLogicalOperator &>(logical_operator), oper, session);
    } break;

    case LogicalOperatorType::JOIN: {
      return create_plan(static_cast<JoinLogicalOperator &>(logical_operator), oper, session);
    } break;

    case LogicalOperatorType::GROUP_BY: {
      return create_plan(static_cast<GroupByLogicalOperator &>(logical_operator), oper, session);
    } break;

      // 新增：ORDER BY case
    case LogicalOperatorType::ORDER_BY: {
      return create_plan(static_cast<OrderByLogicalOperator &>(logical_operator), oper, session);
    } break;

    case LogicalOperatorType::LIMIT: {
      return create_plan(static_cast<LimitLogicalOperator &>(logical_operator), oper, session);
    } break;

    case LogicalOperatorType::UNION: {
      return create_plan(static_cast<UnionLogicalOperator &>(logical_operator), oper, session);
    } break;

    default: {
      ASSERT(false, "unknown logical operator type");
      return RC::INVALID_ARGUMENT;
    }
  }
  return rc;
}

RC PhysicalPlanGenerator::create_vec(LogicalOperator &logical_operator, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  RC rc = RC::SUCCESS;

  switch (logical_operator.type()) {
    case LogicalOperatorType::TABLE_GET: {
      return create_vec_plan(static_cast<TableGetLogicalOperator &>(logical_operator), oper, session);
    } break;
    case LogicalOperatorType::PROJECTION: {
      return create_vec_plan(static_cast<ProjectLogicalOperator &>(logical_operator), oper, session);
    } break;
    case LogicalOperatorType::GROUP_BY: {
      return create_vec_plan(static_cast<GroupByLogicalOperator &>(logical_operator), oper, session);
    } break;
    case LogicalOperatorType::EXPLAIN: {
      return create_vec_plan(static_cast<ExplainLogicalOperator &>(logical_operator), oper, session);
    } break;
    default: {
      LOG_WARN("unknown logical operator type: %d", logical_operator.type());
      return RC::INVALID_ARGUMENT;
    }
  }
  return rc;
}

RC PhysicalPlanGenerator::create_plan(TableGetLogicalOperator &table_get_oper, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  // vector<unique_ptr<Expression>> &predicates = table_get_oper.predicates();
  vector<unique_ptr<Expression>> predicates = std::move(table_get_oper.predicates());
  // 看看是否有可以用于索引查找的表达式
  Table *table = table_get_oper.table();

  Index     *index      = nullptr;
  ValueExpr *value_expr = nullptr;
  // --- 全文索引检查 ---
  // 遍历谓词，查找 MATCH...AGAINST 表达式
  unique_ptr<ExprMatchAgainst> match_expr = nullptr;
  // size_t match_expr_idx = -1;
  
  // 原有的 循环逻辑无法处理 `MATCH(...) > 0` 这种 COMPARISON 表达式。
  // 修改
  for (size_t i = 0; i < predicates.size(); ++i) {
    Expression* pred = predicates[i].get();
    ExprMatchAgainst* found_match_expr = nullptr;

    // 检查谓词是否为 `COMPARISON` 类型
    if (pred->type() == ExprType::COMPARISON) {
      auto* comp_expr = static_cast<ComparisonExpr*>(pred);

      // 检查比较的左侧是否为 MATCH 表达式
      if (comp_expr->left()->type() == ExprType::MATCH_AGAINST) {
        found_match_expr = static_cast<ExprMatchAgainst*>(comp_expr->left().get());
      } 
      // 检查比较的右侧是否为 MATCH 表达式
      else if (comp_expr->right()->type() == ExprType::MATCH_AGAINST) {
        found_match_expr = static_cast<ExprMatchAgainst*>(comp_expr->right().get());
      }
    }

    // 如果在 COMPARISON 中找到了 MATCH 表达式
    if (found_match_expr != nullptr) {
      // 找到了 MATCH 表达式, 尝试查找对应的 FullTextIndex
      FieldExpr* col_expr = static_cast<FieldExpr*>(found_match_expr->column_expr().get());
      Index* fts_index = table->find_index_by_field(col_expr->field_name()); //

      if (fts_index != nullptr && fts_index->index_meta().index_type() == IndexMeta::IndexType::FULLTEXT) {
        LOG_TRACE("use full text index scan");

        // 确认使用 FTS，我们必须 "窃取" ExprMatchAgainst
        // 并销毁外层的 ComparisonExpr
        auto* comp_expr = static_cast<ComparisonExpr*>(predicates[i].release());
        if (comp_expr->left()->type() == ExprType::MATCH_AGAINST) {
          match_expr.reset(static_cast<ExprMatchAgainst*>(comp_expr->left().release()));
        } else {
          match_expr.reset(static_cast<ExprMatchAgainst*>(comp_expr->right().release()));
        }
        delete comp_expr; // 删除空的 ComparisonExpr 壳

        // 从谓词列表中移除该表达式
        predicates.erase(predicates.begin() + i);

        auto fts_scan_op = new FullTextIndexScanOperator(table, static_cast<FullTextIndex*>(fts_index),
                                                        table_get_oper.read_write_mode(), std::move(match_expr));
        fts_scan_op->set_predicates(std::move(predicates));
        oper = unique_ptr<PhysicalOperator>(fts_scan_op);
        return RC::SUCCESS;
      }
      // 如果找到了 MATCH 但没有 FTS 索引，我们什么也不做。
      // 谓词 (e.g., MATCH(...) > 0) 仍保留在列表中，
      // 它将在 TableScan 中被评估（并返回 0.0f）。
    }
  }

  // 如果我们走到了这里，说明没有使用 FTS 索引。
  // 现在检查 B-Tree 索引（原有逻辑）
  for (auto &expr : predicates) {
    if (expr->type() == ExprType::COMPARISON) {
      auto comparison_expr = static_cast<ComparisonExpr *>(expr.get());
      // 原写法，= 和 <>，这两种条件可以使用索引，但其实不正确，不等于查询不应该使用索引
      // if (comparison_expr->comp() != EQUAL_TO && comparison_expr->comp() != NOT_EQUAL) {
      if (comparison_expr->comp() != EQUAL_TO) {
        continue;
      }

      unique_ptr<Expression> &left_expr  = comparison_expr->left();
      unique_ptr<Expression> &right_expr = comparison_expr->right();
      // 使用索引的条件：左右一边是值，一边是字段
      if (left_expr->type() != ExprType::VALUE && right_expr->type() != ExprType::VALUE) {
        continue;
      }

      FieldExpr *field_expr = nullptr;
      if (left_expr->type() == ExprType::FIELD) {
        ASSERT(right_expr->type() == ExprType::VALUE, "right expr should be a value expr while left is field expr");
        field_expr = static_cast<FieldExpr *>(left_expr.get());
        value_expr = static_cast<ValueExpr *>(right_expr.get());
      } else if (right_expr->type() == ExprType::FIELD) {
        ASSERT(left_expr->type() == ExprType::VALUE, "left expr should be a value expr while right is a field expr");
        field_expr = static_cast<FieldExpr *>(right_expr.get());
        value_expr = static_cast<ValueExpr *>(left_expr.get());
      }

      if (field_expr == nullptr) {
        continue;
      }

      // 根据字段寻找是否有可用的索引
      const Field &field = field_expr->field();
      index              = table->find_index_by_field(field.field_name());
      // 找到一个就可以了，直接使用该索引
      if (nullptr != index) {
        break;
      }
    }
  }

  if (index != nullptr) {
    ASSERT(value_expr != nullptr, "got an index but value expr is null ?");

    const Value               &value           = value_expr->get_value();
    // 索引扫描器的左右 value 目前是同一个，通过条件优化，左右值里面包含 NULL 的条件不会到这里，也就是说这里的 value 不可能是 NULL
    IndexScanPhysicalOperator *index_scan_oper = new IndexScanPhysicalOperator(table,
        index,
        table_get_oper.read_write_mode(),
        &value,
        true /*left_inclusive*/,
        &value,
        true /*right_inclusive*/);

    index_scan_oper->set_predicates(std::move(predicates));
    index_scan_oper->set_table_alias(table_get_oper.table_alias());
    oper = unique_ptr<PhysicalOperator>(index_scan_oper);
    LOG_TRACE("use index scan");
  } else {
    auto table_scan_oper = new TableScanPhysicalOperator(table, table_get_oper.read_write_mode());
    table_scan_oper->set_predicates(std::move(predicates));
    table_scan_oper->set_table_alias(table_get_oper.table_alias());
    oper = unique_ptr<PhysicalOperator>(table_scan_oper);
    LOG_TRACE("use table scan");
  }

  return RC::SUCCESS;
}

RC PhysicalPlanGenerator::create_plan(PredicateLogicalOperator &pred_oper, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  // 两个操作：为子算子创建物理算子 + 创建谓词物理算子（将表达式移入）
  vector<unique_ptr<LogicalOperator>> &children_opers = pred_oper.children();
  ASSERT(children_opers.size() == 1, "predicate logical operator's sub oper number should be 1");

  LogicalOperator &child_oper = *children_opers.front();

  unique_ptr<PhysicalOperator> child_phy_oper;
  RC                           rc = create(child_oper, child_phy_oper, session);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to create child operator of predicate operator. rc=%s", strrc(rc));
    return rc;
  }

  vector<unique_ptr<Expression>> &expressions = pred_oper.expressions();
  ASSERT(expressions.size() == 1, "predicate logical operator's children should be 1");

  Expression *predicate_expr = expressions.front().get();

  // 检查谓词表达式的类型，并为其中的子查询创建物理算子
  if (predicate_expr->type() == ExprType::CONJUNCTION) {
    // 联结表达式：遍历所有子表达式
    ConjunctionExpr *conj_expr = static_cast<ConjunctionExpr *>(predicate_expr);

    for (auto &child_expr : conj_expr->children()) {
      if (child_expr->type() == ExprType::COMPARISON) {
        ComparisonExpr *comp_expr = static_cast<ComparisonExpr *>(child_expr.get());

        // 处理左表达式
        rc = create_subquery_physical_operator(comp_expr->left().get(), session);
        if (rc != RC::SUCCESS) {
          LOG_WARN("failed to create physical operator for left subquery in conjunction. rc=%s", strrc(rc));
          return rc;
        }

        // 处理右表达式
        rc = create_subquery_physical_operator(comp_expr->right().get(), session);
        if (rc != RC::SUCCESS) {
          LOG_WARN("failed to create physical operator for right subquery in conjunction. rc=%s", strrc(rc));
          return rc;
        }
      }
    }
    // 需要注意如果 conjunction 表达式只有一个子表达式，那么会被优化替换为该子表达式，所以这里需要有 COMPARISON 的判断
  } else if(predicate_expr->type() == ExprType::COMPARISON) {
    ComparisonExpr *comp_expr = static_cast<ComparisonExpr *>(predicate_expr);

    // 处理左表达式
    rc = create_subquery_physical_operator(comp_expr->left().get(), session);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to create physical operator for left subquery in comparison. rc=%s", strrc(rc));
      return rc;
    }

    // 处理右表达式
    rc = create_subquery_physical_operator(comp_expr->right().get(), session);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to create physical operator for right subquery in comparison. rc=%s", strrc(rc));
      return rc;
    }
  }

  unique_ptr<Expression> expression = std::move(expressions.front());
  oper = unique_ptr<PhysicalOperator>(new PredicatePhysicalOperator(std::move(expression)));
  oper->add_child(std::move(child_phy_oper));
  return rc;
}

RC PhysicalPlanGenerator::create_plan(ProjectLogicalOperator &project_oper, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  vector<unique_ptr<LogicalOperator>> &child_opers = project_oper.children();

  unique_ptr<PhysicalOperator> child_phy_oper;

  RC rc = RC::SUCCESS;
  if (!child_opers.empty()) {
    LogicalOperator *child_oper = child_opers.front().get();

    rc = create(*child_oper, child_phy_oper, session);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to create project logical operator's child physical operator. rc=%s", strrc(rc));
      return rc;
    }
  }

  auto project_operator = make_unique<ProjectPhysicalOperator>(std::move(project_oper.expressions()));
  if (child_phy_oper) {
    project_operator->add_child(std::move(child_phy_oper));
  }
  // 因为子算子可能被优化掉，所以不能通过这里有没有添加子算子来判断投影逻辑算子是否有子算子，而是通过逻辑算子的 ever_had_child 信息。
  static_cast<ProjectPhysicalOperator*>(project_operator.get())->set_ever_had_child(project_oper.ever_had_child());

  oper = std::move(project_operator);

  LOG_TRACE("create a project physical operator");
  return rc;
}

RC PhysicalPlanGenerator::create_plan(InsertLogicalOperator &insert_oper, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  Table                  *table           = insert_oper.table();
  vector<Value>          &values          = insert_oper.values();
  InsertPhysicalOperator *insert_phy_oper = new InsertPhysicalOperator(table, std::move(values));
  oper.reset(insert_phy_oper);
  return RC::SUCCESS;
}

RC PhysicalPlanGenerator::create_plan(DeleteLogicalOperator &delete_oper, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  vector<unique_ptr<LogicalOperator>> &child_opers = delete_oper.children();

  unique_ptr<PhysicalOperator> child_physical_oper;

  RC rc = RC::SUCCESS;
  if (!child_opers.empty()) {
    LogicalOperator *child_oper = child_opers.front().get();

    rc = create(*child_oper, child_physical_oper, session);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to create physical operator. rc=%s", strrc(rc));
      return rc;
    }
  }

  oper = unique_ptr<PhysicalOperator>(new DeletePhysicalOperator(delete_oper.table()));

  if (child_physical_oper) {
    oper->add_child(std::move(child_physical_oper));
  }
  return rc;
}

// vvvvvvvvvv 新增函数 vvvvvvvvvv
RC PhysicalPlanGenerator::create_plan(UpdateLogicalOperator &update_oper, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  RC rc = RC::SUCCESS;

  // 1. 为 UPDATE SET 表达式中的子查询创建物理算子
  std::vector<UpdateFieldInfo> &update_fields = update_oper.update_fields();
  for (UpdateFieldInfo &field_info : update_fields) {
    if (field_info.value) {
      rc = create_subquery_physical_operator(field_info.value.get(), session);
      if (rc != RC::SUCCESS) {
        LOG_WARN("failed to create physical operator for subquery in update expression. rc=%s", strrc(rc));
        return rc;
      }
    }
  }

  // 2. 递归地为其子算子创建物理计划
  vector<unique_ptr<LogicalOperator>> &child_opers = update_oper.children();
  unique_ptr<PhysicalOperator>         child_physical_oper;
  if (child_opers.size() != 1) {
    // 任何谓词算子都有可能被优化，此时子算子数量不为1
    LOG_WARN("Update operator should have exactly one child, if optimized, check the optimizer. child size=%d", child_opers.size());
  }
  else{
    rc = create(*child_opers.front(), child_physical_oper, session);
    if (RC::SUCCESS != rc) {
      LOG_WARN("failed to create child physical operator for update operator", "rc", strrc(rc));
      return rc;
    }
  }
  // 3. 创建 UpdatePhysicalOperator，使用新的多字段构造函数
  auto update_phy_oper = make_unique<UpdatePhysicalOperator>(update_oper.table(), std::move(update_oper.update_fields()));
  // 将子物理计划设置为其子节点
  if(child_physical_oper) {
    update_phy_oper->add_child(std::move(child_physical_oper));
  }

  oper = std::move(update_phy_oper);
  return rc;
}
// ^^^^^^^^^^ 新增函数 ^^^^^^^^^^

RC PhysicalPlanGenerator::create_plan(ExplainLogicalOperator &explain_oper, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  vector<unique_ptr<LogicalOperator>> &child_opers = explain_oper.children();

  RC rc = RC::SUCCESS;

  unique_ptr<PhysicalOperator> explain_physical_oper(new ExplainPhysicalOperator);
  for (unique_ptr<LogicalOperator> &child_oper : child_opers) {
    unique_ptr<PhysicalOperator> child_physical_oper;
    rc = create(*child_oper, child_physical_oper, session);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to create child physical operator. rc=%s", strrc(rc));
      return rc;
    }

    explain_physical_oper->add_child(std::move(child_physical_oper));
  }

  oper = std::move(explain_physical_oper);
  return rc;
}

RC PhysicalPlanGenerator::create_plan(JoinLogicalOperator &join_oper, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  RC rc = RC::SUCCESS;

  vector<unique_ptr<LogicalOperator>> &child_opers = join_oper.children();
  if (child_opers.size() != 2) {
    LOG_WARN("join operator should have 2 children, but have %d", child_opers.size());
    return RC::INTERNAL;
  }

  // 为左右子算子创建物理算子
  unique_ptr<PhysicalOperator> left_phy_oper;
  rc = create(*child_opers[0], left_phy_oper, session);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to create left physical operator. rc=%s", strrc(rc));
    return rc;
  }

  unique_ptr<PhysicalOperator> right_phy_oper;
  rc = create(*child_opers[1], right_phy_oper, session);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to create right physical operator. rc=%s", strrc(rc));
    return rc;
  }

  // 判断是否使用 Hash Join
  if (session->hash_join_on() && can_use_hash_join(join_oper)) {
    LOG_TRACE("use hash join");

    auto hash_join_oper = make_unique<HashJoinPhysicalOperator>();
    hash_join_oper->add_child(std::move(left_phy_oper));
    hash_join_oper->add_child(std::move(right_phy_oper));

    // 传递连接条件
    vector<unique_ptr<Expression>> &join_predicates = join_oper.get_join_predicates();
    if (!join_predicates.empty()) {
      hash_join_oper->set_predicates(std::move(join_predicates));
    }

    oper = std::move(hash_join_oper);
  } else {
    LOG_TRACE("use nested loop join");

    auto nested_loop_join_oper = make_unique<NestedLoopJoinPhysicalOperator>();
    nested_loop_join_oper->add_child(std::move(left_phy_oper));
    nested_loop_join_oper->add_child(std::move(right_phy_oper));

    // 传递连接条件
    vector<unique_ptr<Expression>> &join_predicates = join_oper.get_join_predicates();
    if (!join_predicates.empty()) {
      nested_loop_join_oper->set_predicates(std::move(join_predicates));
    }

    oper = std::move(nested_loop_join_oper);
  }
  return rc;
}

bool PhysicalPlanGenerator::can_use_hash_join(JoinLogicalOperator &join_oper)
{
  // 检查是否有等值连接条件
  vector<unique_ptr<Expression>> &predicates = join_oper.get_join_predicates();

  for (auto &predicate : predicates) {
    if (predicate->type() != ExprType::COMPARISON) {
      continue;
    }

    ComparisonExpr *comp_expr = static_cast<ComparisonExpr *>(predicate.get());

    // 至少有一个等值连接条件就可以使用 Hash Join
    if (comp_expr->comp() == CompOp::EQUAL_TO) {
      Expression *left  = comp_expr->left().get();
      Expression *right = comp_expr->right().get();

      // 确保两边都是字段表达式
      if (left->type() == ExprType::FIELD && right->type() == ExprType::FIELD) {
        return true;
      }
    }
  }

  return false;
}

RC PhysicalPlanGenerator::create_plan(CalcLogicalOperator &logical_oper, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  RC rc = RC::SUCCESS;

  CalcPhysicalOperator *calc_oper = new CalcPhysicalOperator(std::move(logical_oper.expressions()));
  oper.reset(calc_oper);
  return rc;
}

RC PhysicalPlanGenerator::create_plan(GroupByLogicalOperator &logical_oper, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  RC rc = RC::SUCCESS;

  vector<unique_ptr<Expression>> &group_by_expressions = logical_oper.group_by_expressions();
  unique_ptr<GroupByPhysicalOperator> group_by_oper;
  // 根据是否有 GROUP BY 字段选择物理算子类型，将聚合表达式和分组表达式移入直接生成物理算子
  if (group_by_expressions.empty()) {
    group_by_oper = make_unique<ScalarGroupByPhysicalOperator>(std::move(logical_oper.aggregate_expressions()), std::move(logical_oper.having_expression()));
  } else {
    group_by_oper = make_unique<HashGroupByPhysicalOperator>(std::move(logical_oper.group_by_expressions()),
        std::move(logical_oper.aggregate_expressions()), std::move(logical_oper.having_expression()));
  }

  ASSERT(logical_oper.children().size() == 1, "group by operator should have 1 child");

  LogicalOperator             &child_oper = *logical_oper.children().front();
  unique_ptr<PhysicalOperator> child_physical_oper;
  rc = create(child_oper, child_physical_oper, session);
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to create child physical operator of group by operator. rc=%s", strrc(rc));
    return rc;
  }

  group_by_oper->add_child(std::move(child_physical_oper));

  oper = std::move(group_by_oper);
  return rc;
}

// 新增：创建 ORDER BY 物理算子的函数
RC PhysicalPlanGenerator::create_plan(
    OrderByLogicalOperator &logical_oper, unique_ptr<PhysicalOperator> &oper, Session *session)
{
  RC rc = RC::SUCCESS;

  // 1. 递归地为子算子创建物理计划
  vector<unique_ptr<LogicalOperator>> &child_opers = logical_oper.children();
  if (child_opers.size() != 1) {
    LOG_WARN("order by operator should have exactly one child");
    return RC::INTERNAL;
  }

  unique_ptr<PhysicalOperator> child_physical_oper;
  rc = create(*child_opers.front(), child_physical_oper, session);
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to create child physical operator for order by operator. rc=%s", strrc(rc));
    return rc;
  }

  // 2. 创建 ORDER BY 物理算子
  auto order_by_phy_oper = make_unique<OrderByPhysicalOperator>(std::move(logical_oper.order_by_nodes()));

  // 3. 将子物理算子设置为其子节点
  order_by_phy_oper->add_child(std::move(child_physical_oper));

  oper = std::move(order_by_phy_oper);
  return RC::SUCCESS;
}

RC PhysicalPlanGenerator::create_plan(
    LimitLogicalOperator &logical_oper, unique_ptr<PhysicalOperator> &oper, Session *session)
{
  RC rc = RC::SUCCESS;

  vector<unique_ptr<LogicalOperator>> &child_opers = logical_oper.children();
  unique_ptr<PhysicalOperator>         child_physical_oper;

  if (!child_opers.empty()) {
    rc = create(*child_opers.front(), child_physical_oper, session);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to create child physical operator for limit operator. rc=%s", strrc(rc));
      return rc;
    }
  }

  auto limit_phy_oper = make_unique<LimitPhysicalOperator>(logical_oper.limit_count());

  if (child_physical_oper) {
    limit_phy_oper->add_child(std::move(child_physical_oper));
  }

  oper = std::move(limit_phy_oper);
  return RC::SUCCESS;
}

RC PhysicalPlanGenerator::create_vec_plan(TableGetLogicalOperator &table_get_oper, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  vector<unique_ptr<Expression>> &predicates = table_get_oper.predicates();
  Table *table = table_get_oper.table();
  TableScanVecPhysicalOperator *table_scan_oper = new TableScanVecPhysicalOperator(table, table_get_oper.read_write_mode());
  table_scan_oper->set_predicates(std::move(predicates));
  oper = unique_ptr<PhysicalOperator>(table_scan_oper);
  LOG_TRACE("use vectorized table scan");

  return RC::SUCCESS;
}

RC PhysicalPlanGenerator::create_vec_plan(GroupByLogicalOperator &logical_oper, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  RC rc = RC::SUCCESS;
  unique_ptr<PhysicalOperator> physical_oper = nullptr;
  if (logical_oper.group_by_expressions().empty()) {
    physical_oper = make_unique<AggregateVecPhysicalOperator>(std::move(logical_oper.aggregate_expressions()));
  } else {
    physical_oper = make_unique<GroupByVecPhysicalOperator>(
      std::move(logical_oper.group_by_expressions()), std::move(logical_oper.aggregate_expressions()));

  }

  ASSERT(logical_oper.children().size() == 1, "group by operator should have 1 child");

  LogicalOperator             &child_oper = *logical_oper.children().front();
  unique_ptr<PhysicalOperator> child_physical_oper;
  rc = create_vec(child_oper, child_physical_oper, session);
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to create child physical operator of group by(vec) operator. rc=%s", strrc(rc));
    return rc;
  }

  physical_oper->add_child(std::move(child_physical_oper));

  oper = std::move(physical_oper);
  return rc;

  return RC::SUCCESS;
}

RC PhysicalPlanGenerator::create_vec_plan(ProjectLogicalOperator &project_oper, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  vector<unique_ptr<LogicalOperator>> &child_opers = project_oper.children();

  unique_ptr<PhysicalOperator> child_phy_oper;

  RC rc = RC::SUCCESS;
  if (!child_opers.empty()) {
    LogicalOperator *child_oper = child_opers.front().get();
    rc                          = create_vec(*child_oper, child_phy_oper, session);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to create project logical operator's child physical operator. rc=%s", strrc(rc));
      return rc;
    }
  }

  auto project_operator = make_unique<ProjectVecPhysicalOperator>(std::move(project_oper.expressions()));

  if (child_phy_oper != nullptr) {
    vector<Expression *> expressions;
    for (auto &expr : project_operator->expressions()) {
      expressions.push_back(expr.get());
    }
    auto expr_operator = make_unique<ExprVecPhysicalOperator>(std::move(expressions));
    expr_operator->add_child(std::move(child_phy_oper));
    project_operator->add_child(std::move(expr_operator));
  }

  oper = std::move(project_operator);

  LOG_TRACE("create a project physical operator");
  return rc;
}


RC PhysicalPlanGenerator::create_vec_plan(ExplainLogicalOperator &explain_oper, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  vector<unique_ptr<LogicalOperator>> &child_opers = explain_oper.children();

  RC rc = RC::SUCCESS;
  // reuse `ExplainPhysicalOperator` in explain vectorized physical plan
  unique_ptr<PhysicalOperator> explain_physical_oper(new ExplainPhysicalOperator);
  for (unique_ptr<LogicalOperator> &child_oper : child_opers) {
    unique_ptr<PhysicalOperator> child_physical_oper;
    rc = create_vec(*child_oper, child_physical_oper, session);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to create child physical operator. rc=%s", strrc(rc));
      return rc;
    }

    explain_physical_oper->add_child(std::move(child_physical_oper));
  }

  oper = std::move(explain_physical_oper);
  return rc;
}


// 检查表达式是否为 SubQueryExpr，如果是则递归为其创建物理算子树
RC PhysicalPlanGenerator::create_subquery_physical_operator(Expression *expr, Session *session)
{
  if (nullptr == expr) {
    return RC::SUCCESS;
  }

  RC rc = RC::SUCCESS;

  // 如果当前表达式是子查询，为其创建物理算子
  if (expr->type() == ExprType::SUBQUERY) {
    SubQueryExpr    *subquery_expr = static_cast<SubQueryExpr *>(expr);
    LogicalOperator *logical_oper  = subquery_expr->logical_operator();

    if (nullptr == logical_oper) {
      LOG_WARN("subquery expression has no logical operator");
      return RC::INTERNAL;
    }

    // 为子查询的逻辑算子创建物理算子
    unique_ptr<PhysicalOperator> subquery_physical_oper;
    rc = create(*logical_oper, subquery_physical_oper, session);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to create physical operator for subquery. rc=%s", strrc(rc));
      return rc;
    }

    // 设置子查询的物理算子
    subquery_expr->set_physical_operator(std::move(subquery_physical_oper));

    LOG_INFO("successfully created physical operator for subquery");
  }

  return RC::SUCCESS;
}

RC PhysicalPlanGenerator::create_plan(
    UnionLogicalOperator &union_oper, unique_ptr<PhysicalOperator> &oper, Session *session)
{
  RC    rc       = RC::SUCCESS;
  auto &children = union_oper.children();
  if (children.size() != 2) {
    LOG_WARN("UnionLogicalOperator should have two children");
    return RC::INTERNAL;
  }

  unique_ptr<PhysicalOperator> left_phy_plan;
  rc = create(*children[0], left_phy_plan, session);
  if (RC::SUCCESS != rc) {
    LOG_WARN("failed to create left physical plan for union", strrc(rc));
    return rc;
  }

  unique_ptr<PhysicalOperator> right_phy_plan;
  rc = create(*children[1], right_phy_plan, session);
  if (RC::SUCCESS != rc) {
    LOG_WARN("failed to create right physical plan for union", strrc(rc));
    return rc;
  }

  auto union_phy_oper = make_unique<UnionPhysicalOperator>(union_oper.is_all());
  union_phy_oper->add_child(std::move(left_phy_plan));
  union_phy_oper->add_child(std::move(right_phy_plan));

  oper = std::move(union_phy_oper);
  return rc;
}

RC PhysicalPlanGenerator::create_plan(ViewGetLogicalOperator &view_get_oper, unique_ptr<PhysicalOperator> &oper, Session* session)
{
  View *view = view_get_oper.view();
  auto view_scan_oper = new ViewScanPhysicalOperator(view);
  
  // 将逻辑算子的谓词传递给物理算子
  vector<unique_ptr<Expression>> &predicates = view_get_oper.predicates();
  if (!predicates.empty()) {
    view_scan_oper->set_predicates(std::move(predicates));
  }
  view_scan_oper->set_view_alias(view_get_oper.view_alias());
  
  oper = unique_ptr<PhysicalOperator>(view_scan_oper);
  LOG_TRACE("use view scan for view");
  return RC::SUCCESS;
}
