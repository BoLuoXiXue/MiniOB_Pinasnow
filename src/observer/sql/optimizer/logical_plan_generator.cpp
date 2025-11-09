#include "sql/optimizer/logical_plan_generator.h"
#include "sql/expr/expression.h" // <-- 确保 expression.h 被包含
#include "storage/field/field.h"   // <-- 1. 新增头文件

#include <unordered_map>

#include "common/log/log.h"

#include "sql/operator/calc_logical_operator.h"
#include "sql/operator/delete_logical_operator.h"
#include "sql/operator/explain_logical_operator.h"
#include "sql/operator/insert_logical_operator.h"
#include "sql/operator/join_logical_operator.h"
#include "sql/operator/logical_operator.h"
#include "sql/operator/predicate_logical_operator.h"
#include "sql/operator/project_logical_operator.h"
#include "sql/operator/table_get_logical_operator.h"
#include "sql/operator/view_get_logical_operator.h"
#include "sql/operator/group_by_logical_operator.h"
#include "sql/operator/union_logical_operator.h"
#include "sql/operator/update_logical_operator.h"
#include "sql/operator/order_by_logical_operator.h" // <-- 新增
#include "sql/operator/limit_logical_operator.h"

#include "sql/stmt/calc_stmt.h"
#include "sql/stmt/delete_stmt.h"
#include "sql/stmt/explain_stmt.h"
#include "sql/stmt/filter_stmt.h"
#include "sql/stmt/insert_stmt.h"
#include "sql/stmt/select_stmt.h"
#include "sql/stmt/union_stmt.h"
#include "sql/stmt/update_stmt.h"
#include "sql/stmt/stmt.h"

#include "sql/expr/expression_iterator.h"

using namespace std;
using namespace common;

RC LogicalPlanGenerator::create(Stmt *stmt, unique_ptr<LogicalOperator> &logical_operator)
{
  RC rc = RC::SUCCESS;
  switch (stmt->type()) {
    case StmtType::CALC: {
      CalcStmt *calc_stmt = static_cast<CalcStmt *>(stmt);

      rc = create_plan(calc_stmt, logical_operator);
    } break;

    case StmtType::SELECT: {
      SelectStmt *select_stmt = static_cast<SelectStmt *>(stmt);

      rc = create_plan(select_stmt, logical_operator);
    } break;

    case StmtType::UNION: {
      UnionStmt *union_stmt = static_cast<UnionStmt *>(stmt);

      rc = create_plan(union_stmt, logical_operator);
    } break;

    case StmtType::INSERT: {
      InsertStmt *insert_stmt = static_cast<InsertStmt *>(stmt);

      rc = create_plan(insert_stmt, logical_operator);
    } break;

    case StmtType::DELETE: {
      DeleteStmt *delete_stmt = static_cast<DeleteStmt *>(stmt);

      rc = create_plan(delete_stmt, logical_operator);
    } break;

    // 新增 update
    case StmtType::UPDATE: {
      UpdateStmt *update_stmt = static_cast<UpdateStmt *>(stmt);
      rc = create_plan(update_stmt, logical_operator);
    } break;

    case StmtType::EXPLAIN: {
      ExplainStmt *explain_stmt = static_cast<ExplainStmt *>(stmt);

      rc = create_plan(explain_stmt, logical_operator);
    } break;
    default: {
      rc = RC::UNIMPLEMENTED;
    }
  }
  return rc;
}

RC LogicalPlanGenerator::create_plan(CalcStmt *calc_stmt, unique_ptr<LogicalOperator> &logical_operator)
{
  logical_operator.reset(new CalcLogicalOperator(std::move(calc_stmt->expressions())));
  return RC::SUCCESS;
}

RC LogicalPlanGenerator::create_plan(SelectStmt *select_stmt, unique_ptr<LogicalOperator> &logical_operator)
{
  // 指向当前构建的最顶层算子，用于连接新的算子
  unique_ptr<LogicalOperator> *last_oper = nullptr;

  unique_ptr<LogicalOperator> table_oper(nullptr);
  last_oper = &table_oper;

  // 恢复对 create_plan(FilterStmt*...) 的调用
  // 构建谓词逻辑算子
  unique_ptr<LogicalOperator> predicate_oper;
  RC rc = RC::SUCCESS;
  if (select_stmt->filter_stmt() != nullptr) {
      rc = create_plan(select_stmt->filter_stmt(), predicate_oper);
      if (OB_FAIL(rc)) {
          LOG_WARN("failed to create predicate logical plan. rc=%s", strrc(rc));
          return rc;
      }
  }

  // 构建表扫描和连接逻辑算子
  const vector<Table *> &tables = select_stmt->tables();
  const vector<string>  &table_aliases = select_stmt->table_aliases();
  const vector<View *>  &views         = select_stmt->views();
  const vector<string>  &view_aliases  = select_stmt->view_aliases();

  int i = 0;
  // 先处理所有表
  for (Table *table : tables) {
    unique_ptr<LogicalOperator> table_get_oper(new TableGetLogicalOperator(table, table_aliases[i], ReadWriteMode::READ_ONLY));
    
    if (table_oper == nullptr) {
      // 第一个表,直接赋值
      table_oper = std::move(table_get_oper);
    } else {
      // 后续表,创建 JoinLogicalOperator 连接
      JoinLogicalOperator *join_oper = new JoinLogicalOperator;
      join_oper->add_child(std::move(table_oper));
      join_oper->add_child(std::move(table_get_oper));
      table_oper = unique_ptr<LogicalOperator>(join_oper);
    }
    ++i;
  }

  // 再处理所有视图
  for (View *view : views) {
    unique_ptr<LogicalOperator> view_get_oper(new ViewGetLogicalOperator(view, view_aliases[i - tables.size()]));
    
    if (table_oper == nullptr) {
      // 第一个视图,直接赋值
      table_oper = std::move(view_get_oper);
    } else {
      // 后续视图,创建 JoinLogicalOperator 连接
      JoinLogicalOperator *join_oper = new JoinLogicalOperator;
      join_oper->add_child(std::move(table_oper));
      join_oper->add_child(std::move(view_get_oper));
      table_oper = unique_ptr<LogicalOperator>(join_oper);
    }
  }

  // 将谓词算子放在表扫描/连接算子之上
  if (predicate_oper) {
    if (*last_oper) {
      predicate_oper->add_child(std::move(*last_oper));
    }

    last_oper = &predicate_oper;
  }

  // 构建分组逻辑算子（包含 HAVING 子句）
  unique_ptr<LogicalOperator> group_by_oper;
  rc = create_group_by_plan(select_stmt, group_by_oper);
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to create group by logical plan. rc=%s", strrc(rc));
    return rc;
  }

  // 将分组算子放在谓词算子之上
  if (group_by_oper) {
    if (*last_oper) {
      group_by_oper->add_child(std::move(*last_oper));
    }

    last_oper = &group_by_oper;
  }

  // 新增：构建 ORDER BY 逻辑算子
  unique_ptr<LogicalOperator> order_by_oper;
  rc = create_order_by_plan(select_stmt, order_by_oper);
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to create order by logical plan. rc=%s", strrc(rc));
    return rc;
  }

  // 将 ORDER BY 算子放在分组算子之上（ORDER BY 在 GROUP BY 之后）
  if (order_by_oper) {
    if (*last_oper) {
      order_by_oper->add_child(std::move(*last_oper));
    }
    last_oper = &order_by_oper;
  }

  // 构建投影逻辑算子
  unique_ptr<LogicalOperator> project_oper = make_unique<ProjectLogicalOperator>(std::move(select_stmt->query_expressions()));
  if (*last_oper) {
    project_oper->add_child(std::move(*last_oper));
    // 设置 投影算子 有子算子，区分无表 select 和 有表 select 场景
    static_cast<ProjectLogicalOperator*>(project_oper.get())->set_ever_had_child(true);
  }

  last_oper = &project_oper;

  // 新增：构建 LIMIT 逻辑算子
  unique_ptr<LogicalOperator> limit_oper;
  rc = create_limit_plan(select_stmt, limit_oper);
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to create limit logical plan. rc=%s", strrc(rc));
    return rc;
  }

  if (limit_oper) {
    if (*last_oper) {
      limit_oper->add_child(std::move(*last_oper));
    }
    last_oper = &limit_oper;
  }

  logical_operator = std::move(*last_oper);
  return RC::SUCCESS;
}

// 新增：创建 ORDER BY 逻辑算子的辅助函数
RC LogicalPlanGenerator::create_order_by_plan(SelectStmt *select_stmt, unique_ptr<LogicalOperator> &logical_operator)
{
  vector<OrderByNode> &order_by_nodes = select_stmt->order_by();

  // 如果没有 ORDER BY 子句，直接返回
  if (order_by_nodes.empty()) {
    logical_operator = nullptr;
    return RC::SUCCESS;
  }

  // 创建 ORDER BY 逻辑算子
  logical_operator = make_unique<OrderByLogicalOperator>(std::move(order_by_nodes));

  return RC::SUCCESS;
}

// 新增：创建 LIMIT 逻辑算子的辅助函数
RC LogicalPlanGenerator::create_limit_plan(SelectStmt *select_stmt, unique_ptr<LogicalOperator> &logical_operator)
{
  int limit_count = select_stmt->limit_count();

  if (limit_count < 0) {
    logical_operator = nullptr;
    return RC::SUCCESS;
  }

  logical_operator = make_unique<LimitLogicalOperator>(limit_count);
  return RC::SUCCESS;
}

  RC LogicalPlanGenerator::create_plan(UnionStmt *union_stmt, unique_ptr<LogicalOperator> &logical_operator)
{
  RC rc = RC::SUCCESS;
  unique_ptr<LogicalOperator> left_plan;
  unique_ptr<LogicalOperator> right_plan;

  // 递归调用 create 方法为左子查询生成逻辑计划
  rc = create(const_cast<Stmt *>(union_stmt->left_stmt()), left_plan);
  if (RC::SUCCESS != rc) {
    LOG_WARN("failed to create logical plan for left child of union", strrc(rc));
    return rc;
  }

  // 递归调用 create 方法为右子查询生成逻辑计划
  rc = create(const_cast<Stmt *>(union_stmt->right_stmt()), right_plan);
  if (RC::SUCCESS != rc) {
    LOG_WARN("failed to create logical plan for right child of union", strrc(rc));
    return rc;
  }
  
  // 验证左右子查询的列数是否匹配
  // 辅助函数：从逻辑计划树的根节点向下遍历，找到第一个ProjectLogicalOperator
  auto find_projection = [](LogicalOperator* op) -> const ProjectLogicalOperator* {
      LogicalOperator* current = op;
      while (current != nullptr) {
          if (current->type() == LogicalOperatorType::PROJECTION) {
              return static_cast<const ProjectLogicalOperator*>(current);
          }
          if (current->children().empty()) {
              return nullptr;
          }
          current = current->children()[0].get();
      }
      return nullptr;
  };

  const ProjectLogicalOperator* left_proj = find_projection(left_plan.get());
  const ProjectLogicalOperator* right_proj = find_projection(right_plan.get());

  if (left_proj == nullptr || right_proj == nullptr) {
      LOG_WARN("Internal error: could not determine column count for UNION subquery.");
      return RC::INTERNAL; 
  }

  if (left_proj->expressions().size() != right_proj->expressions().size()) {
      LOG_WARN("The used SELECT statements have a different number of columns.");
      return RC::SCHEMA_COLUMN_MISMATCH;
  }

  // 创建 LogicalUnionOperator 并将左右子计划作为其子节点
  unique_ptr<UnionLogicalOperator> union_op = make_unique<UnionLogicalOperator>(union_stmt->is_all());
  union_op->add_child(std::move(left_plan));
  union_op->add_child(std::move(right_plan));

  logical_operator = std::move(union_op);
  return rc;
}

RC LogicalPlanGenerator::create_plan(FilterStmt *filter_stmt, unique_ptr<LogicalOperator> &logical_operator)
{
  RC rc = RC::SUCCESS;
  // 首先为 FilterStmt 中的所有子查询创建逻辑算子
  rc = create_subquery_operators_for_filter(filter_stmt);
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to create subquery operators for WHERE clause. rc=%s", strrc(rc));
    return rc;
  }

  // 使用 AND 连接所有比较表达式
  unique_ptr<ConjunctionExpr> conjunction_expr;
  // 调用 create_conjunction_expr 来通过 filter_stmt 构建联结表达式
  rc = create_conjunction_expr(filter_stmt, conjunction_expr);
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to create conjunction expression. rc=%s", strrc(rc));
    return rc;
  }
  // 构建谓词逻辑算子
  // 先创建一个空指针
  unique_ptr<PredicateLogicalOperator> predicate_oper;
  if(conjunction_expr) {
    /// 从联结表达式创建谓词逻辑算子
    predicate_oper = unique_ptr<PredicateLogicalOperator>(new PredicateLogicalOperator(std::move(conjunction_expr)));
  }
  logical_operator = std::move(predicate_oper);
  return rc;
}

RC LogicalPlanGenerator::create_subquery_operators_for_filter(FilterStmt *filter_stmt)
{
  if (nullptr == filter_stmt) {
    return RC::SUCCESS;
  }

  const vector<FilterUnit *> &filter_units = filter_stmt->filter_units();

  for (FilterUnit *unit : filter_units) {
    // 处理左表达式
    Expression *left_expr = unit->left().get();
    if (left_expr != nullptr && left_expr->type() == ExprType::SUBQUERY) {
      SubQueryExpr *subquery_expr = static_cast<SubQueryExpr *>(left_expr);
      SelectStmt   *select_stmt   = subquery_expr->select_stmt();

      if (nullptr == select_stmt) {
        LOG_WARN("subquery expression has no select statement in left expression");
        return RC::INTERNAL;
      }

      // 为子查询创建逻辑算子
      unique_ptr<LogicalOperator> subquery_logical_oper;
      RC                          rc = create_plan(select_stmt, subquery_logical_oper);
      if (OB_FAIL(rc)) {
        LOG_WARN("failed to create logical operator for left subquery. rc=%s", strrc(rc));
        return rc;
      }

      // 设置子查询的逻辑算子
      subquery_expr->set_logical_operator(std::move(subquery_logical_oper));

      LOG_INFO("successfully created logical operator for left subquery");
    }

    // 处理右表达式
    Expression *right_expr = unit->right().get();
    if (right_expr != nullptr && right_expr->type() == ExprType::SUBQUERY) {
      SubQueryExpr *subquery_expr = static_cast<SubQueryExpr *>(right_expr);
      SelectStmt   *select_stmt   = subquery_expr->select_stmt();

      if (nullptr == select_stmt) {
        LOG_WARN("subquery expression has no select statement in right expression");
        return RC::INTERNAL;
      }

      // 为子查询创建逻辑算子
      unique_ptr<LogicalOperator> subquery_logical_oper;
      RC                          rc = create_plan(select_stmt, subquery_logical_oper);
      if (OB_FAIL(rc)) {
        LOG_WARN("failed to create logical operator for right subquery. rc=%s", strrc(rc));
        return rc;
      }

      // 设置子查询的逻辑算子
      subquery_expr->set_logical_operator(std::move(subquery_logical_oper));

      LOG_INFO("successfully created logical operator for right subquery");
    }
  }

  return RC::SUCCESS;
}

RC LogicalPlanGenerator::create_conjunction_expr(FilterStmt *filter_stmt, unique_ptr<ConjunctionExpr> &conjunction_expr)
{
  RC rc = RC::SUCCESS;

  vector<unique_ptr<Expression>> cmp_exprs;
  vector<FilterUnit *>    &filter_units = filter_stmt->filter_units();
  ConditionConjunction           conjunction_type = filter_stmt->conjunction();

  // 遍历每个 FilterUnit，构建比较表达式
  for (FilterUnit *filter_unit : filter_units) {
    // 获取左右表达式（已经是绑定后的表达式）
    unique_ptr<Expression> &left_expr  = filter_unit->left();
    unique_ptr<Expression> &right_expr = filter_unit->right();

    // 子查询的 exists 没有左表达式
    if(left_expr == nullptr) {
      // 如果左表达式为空，则使用右表达式
      unique_ptr<Expression> &right = right_expr;
      // 创建一个新的比较表达式
      ComparisonExpr *cmp_expr = new ComparisonExpr(filter_unit->comp(), nullptr, std::move(right));
      cmp_exprs.emplace_back(cmp_expr);
      continue;
    }
    
    // 获得左右表达式，停止使用拷贝
    unique_ptr<Expression> &left  = left_expr;
    unique_ptr<Expression> &right = right_expr;

    // 类型转换处理：如果左右表达式值的类型不同，需要进行隐式类型转换。但是 IS NULL 和 IS NOT NULL
    // 不需要类型转换，因为它们只检查 NULL 状态，确保左 value 保持原样以便在 comparisonexpr 中检查其是否是 NULL。
    if (left->value_type() != right->value_type() && filter_unit->comp() != CompOp::IS_NULL && filter_unit->comp() != CompOp::IS_NOT_NULL) {
      // 计算隐式转换的代价，选择代价较小的一方进行转换
      auto left_to_right_cost = implicit_cast_cost(left->value_type(), right->value_type());
      auto right_to_left_cost = implicit_cast_cost(right->value_type(), left->value_type());

      if (left_to_right_cost <= right_to_left_cost && left_to_right_cost != INT32_MAX) {
        // 左侧转换为右侧类型
        ExprType left_type = left->type();
        auto     cast_expr = make_unique<CastExpr>(std::move(left), right->value_type());

        if (left_type == ExprType::VALUE) {
          Value left_val;
          rc = cast_expr->try_get_value(left_val);
          if (OB_FAIL(rc)) {
            LOG_WARN("failed to get value from left child. rc=%s", strrc(rc));
            return rc;
          }
          left = make_unique<ValueExpr>(left_val);
        } else {
          left = std::move(cast_expr);
        }

      } else if (right_to_left_cost < left_to_right_cost && right_to_left_cost != INT32_MAX) {
        // 右侧转换为左侧类型
        ExprType right_type = right->type();
        auto     cast_expr  = make_unique<CastExpr>(std::move(right), left->value_type());

        if (right_type == ExprType::VALUE) {
          Value right_val;
          rc = cast_expr->try_get_value(right_val);
          if (OB_FAIL(rc)) {
            LOG_WARN("failed to get value from right child. rc=%s", strrc(rc));
            return rc;
          }
          right = make_unique<ValueExpr>(right_val);
        } else {
          right = std::move(cast_expr);
        }

      } else {
        // 无法进行类型转换
        rc = RC::UNSUPPORTED;
        LOG_WARN("unsupported cast from %s to %s", 
                 attr_type_to_string(left->value_type()), 
                 attr_type_to_string(right->value_type()));
        return rc;
      }
    }

    // 创建比较表达式
    ComparisonExpr *cmp_expr = new ComparisonExpr(filter_unit->comp(), std::move(left), std::move(right));
    cmp_exprs.emplace_back(cmp_expr);
  }

  // 构建联结表达式，根据连接类型选择 AND 或 OR
  if (!cmp_exprs.empty()) {
    ConjunctionExpr::Type type =
        (conjunction_type == ConditionConjunction::AND) ? ConjunctionExpr::Type::AND : ConjunctionExpr::Type::OR;
    conjunction_expr = make_unique<ConjunctionExpr>(type, cmp_exprs);
  }

  return rc;
}

int LogicalPlanGenerator::implicit_cast_cost(AttrType from, AttrType to)
{
  if (from == to) {
    return 0;
  }
  return DataType::type_instance(from)->cast_cost(to);
}

RC LogicalPlanGenerator::create_plan(InsertStmt *insert_stmt, unique_ptr<LogicalOperator> &logical_operator)
{
  Table        *table = insert_stmt->table();
  vector<Value> values(insert_stmt->values(), insert_stmt->values() + insert_stmt->value_amount());

  InsertLogicalOperator *insert_operator = new InsertLogicalOperator(table, values);
  logical_operator.reset(insert_operator);
  return RC::SUCCESS;
}

RC LogicalPlanGenerator::create_plan(DeleteStmt *delete_stmt, unique_ptr<LogicalOperator> &logical_operator)
{
  Table                      *table       = delete_stmt->table();
  View                       *view        = delete_stmt->view();
  FilterStmt                 *filter_stmt = delete_stmt->filter_stmt();
  
  unique_ptr<LogicalOperator> table_get_oper;
  if (view != nullptr) {
    // 如果是对视图的删除，创建 ViewGetLogicalOperator
    table_get_oper = make_unique<ViewGetLogicalOperator>(view);
  } else {
    // 否则创建 TableGetLogicalOperator
    table_get_oper = make_unique<TableGetLogicalOperator>(table, ReadWriteMode::READ_WRITE);
  }

  unique_ptr<LogicalOperator> predicate_oper;

  RC rc = create_plan(filter_stmt, predicate_oper);
  if (rc != RC::SUCCESS) {
    return rc;
  }

  unique_ptr<LogicalOperator> delete_oper(new DeleteLogicalOperator(table));

  if (predicate_oper) {
    predicate_oper->add_child(std::move(table_get_oper));
    delete_oper->add_child(std::move(predicate_oper));
  } else {
    delete_oper->add_child(std::move(table_get_oper));
  }

  logical_operator = std::move(delete_oper);
  return rc;
}

RC LogicalPlanGenerator::create_plan(ExplainStmt *explain_stmt, unique_ptr<LogicalOperator> &logical_operator)
{
  unique_ptr<LogicalOperator> child_oper;

  Stmt *child_stmt = explain_stmt->child();

  RC rc = create(child_stmt, child_oper);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to create explain's child operator. rc=%s", strrc(rc));
    return rc;
  }

  logical_operator = unique_ptr<LogicalOperator>(new ExplainLogicalOperator);
  logical_operator->add_child(std::move(child_oper));
  return rc;
}

RC LogicalPlanGenerator::create_group_by_plan(SelectStmt *select_stmt, unique_ptr<LogicalOperator> &logical_operator)
{
  vector<unique_ptr<Expression>> &group_by_expressions = select_stmt->group_by();
  vector<Expression *> aggregate_expressions;
  vector<unique_ptr<Expression>> &query_expressions = select_stmt->query_expressions();

  // 聚合相关的查询表达式（query_expressions） pos 机制如下：
  // 1. 和 GROUP BY 中的表达式匹配，则 pos 为其在 GROUP BY 列表中的序号
  // 2. 属于聚合函数表达式，pos 为 group_by 数量 + 当前聚合序号

  // 聚合表达式收集器
  function<RC(unique_ptr<Expression>&)> collector = [&](unique_ptr<Expression> &expr) -> RC {
    RC rc = RC::SUCCESS;
    if (expr->type() == ExprType::AGGREGATION) {
      // 为聚合表达式设置位置索引：group_by列表的表达式数量 + 当前聚合序号
      expr->set_pos(aggregate_expressions.size() + group_by_expressions.size());
      aggregate_expressions.push_back(expr.get());
    }
    // 递归遍历子表达式
    rc = ExpressionIterator::iterate_child_expr(*expr, collector);
    return rc;
  };

  // GROUP BY 表达式绑定器，绑定查询表达式中的字段（非聚合表达式）到 GROUP BY 表达式，即确定该字段在 GROUP BY 表达式列表的位置索引
  function<RC(unique_ptr<Expression>&)> bind_group_by_expr = [&](unique_ptr<Expression> &expr) -> RC {
    RC rc = RC::SUCCESS;
    for (size_t i = 0; i < group_by_expressions.size(); i++) {
      auto &group_by = group_by_expressions[i];
      // 如果遇到聚合表达式，停止绑定
      if (expr->type() == ExprType::AGGREGATION) {
        break;
        // 将查询表达式中的字段与 GROUP BY 表达式匹配，如果匹配成功，设置位置索引为 GROUP BY 表达式列表中的序号
      } else if (expr->equal(*group_by)) {
        expr->set_pos(i);
        continue;
      } else {
        rc = ExpressionIterator::iterate_child_expr(*expr, bind_group_by_expr);
      }
    }
    return rc;
  };

  // 未绑定列检测器，检查是否有未绑定的列
 bool found_unbound_column = false;
  function<RC(unique_ptr<Expression>&)> find_unbound_column = [&](unique_ptr<Expression> &expr) -> RC {
    RC rc = RC::SUCCESS;
    if (expr->type() == ExprType::AGGREGATION) {
      // do nothing
      // pos != -1 表示已经绑定到 GROUP BY 的列上（在 ）
    } else if (expr->pos() != -1) {
      // do nothing
      // pos 为 -1,意味着没有绑定，那么该查询字段既不在 GROUP BY 中，也不是聚合函数，不符合 SQL 语法
      // 虽然不允许出现未绑定列，但允许出现常量表达式等其他类型的表达式
    } else if (expr->type() == ExprType::FIELD) {
      found_unbound_column = true;
    }else {
      // 递归遍历子表达式
      rc = ExpressionIterator::iterate_child_expr(*expr, find_unbound_column);
    }
    return rc;
  };

  // 绑定 GROUP BY 表达式
  for (unique_ptr<Expression> &expression : query_expressions) {
    bind_group_by_expr(expression);
  }

  // 检测未绑定的列
  for (unique_ptr<Expression> &expression : query_expressions) {
    find_unbound_column(expression);
  }

  // collect all aggregate expressions
  for (unique_ptr<Expression> &expression : query_expressions) {
    collector(expression);
  }

  // 新增：处理 HAVING 子句中的表达式
  unique_ptr<ConjunctionExpr> having_conjunction_expr;
  FilterStmt *having_filter_stmt = select_stmt->having_filter_stmt();

  if (having_filter_stmt != nullptr) {
    vector<FilterUnit *> &having_units = having_filter_stmt->filter_units();

    for (FilterUnit *filter_unit : having_units) {
      // 注意这里使用引用而不能用 copy，否则 collector 函数将原始指针其收集到 aggregate_expressions 之后会空悬
      unique_ptr<Expression> &left_expr  = filter_unit->left();
      unique_ptr<Expression> &right_expr = filter_unit->right();

      // 绑定 HAVING 表达式到 GROUP BY 或聚合函数
      bind_group_by_expr(left_expr);
      bind_group_by_expr(right_expr);

      // 检查未绑定的列
      find_unbound_column(left_expr);
      find_unbound_column(right_expr);

      // 收集 HAVING 中的聚合表达式
      collector(left_expr);
      collector(right_expr);
    }
    // 创建相应的 联结表达式
    // 调用 create_conjunction_expr 来通过 filter_stmt 构建联结表达式
    RC rc = create_conjunction_expr(having_filter_stmt, having_conjunction_expr);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to create conjunction expression. rc=%s", strrc(rc));
      return rc;
    }
  }

  if (group_by_expressions.empty() && aggregate_expressions.empty()) {
    // 既没有group by也没有聚合函数，不需要group by
    return RC::SUCCESS;
  }

  // 只有在有聚合函数或者有group by语句的情况下，才会进行未绑定列的检查
  if (found_unbound_column) {
    LOG_WARN("column must appear in the GROUP BY clause or must be part of an aggregate function");
    return RC::INVALID_ARGUMENT;
  }

  // 如果只需要聚合，但是没有group by 语句，需要生成一个空的group by 语句

  // 创建 GroupByLogicalOperator，传入 HAVING 表达式
  auto group_by_oper = make_unique<GroupByLogicalOperator>(std::move(group_by_expressions),
      std::move(aggregate_expressions),
      std::move(having_conjunction_expr));  // 新增

  logical_operator = std::move(group_by_oper);
  return RC::SUCCESS;
}

RC LogicalPlanGenerator::create_subquery_operators_for_update(UpdateStmt *update_stmt)
{
  if (nullptr == update_stmt) {
    return RC::SUCCESS;
  }

  std::vector<UpdateFieldInfo> &update_fields = update_stmt->update_fields();
  
  // 遍历每个更新字段的表达式，查找并处理子查询
  for (UpdateFieldInfo &field_info : update_fields) {
    Expression *expr = field_info.value.get();
    if (nullptr != expr && expr->type() == ExprType::SUBQUERY) {
      SubQueryExpr *subquery_expr = static_cast<SubQueryExpr *>(expr);
      SelectStmt   *select_stmt   = subquery_expr->select_stmt();

      if (nullptr == select_stmt) {
        LOG_WARN("subquery expression has no select statement in update expression");
        return RC::INTERNAL;
      }

      // 为子查询创建逻辑算子
      unique_ptr<LogicalOperator> subquery_logical_oper;
      RC                          rc = create_plan(select_stmt, subquery_logical_oper);
      if (OB_FAIL(rc)) {
        LOG_WARN("failed to create logical operator for subquery in update expression. rc=%s", strrc(rc));
        return rc;
      }

      // 设置子查询的逻辑算子
      subquery_expr->set_logical_operator(std::move(subquery_logical_oper));

      LOG_INFO("successfully created logical operator for subquery in update expression");
    }
  }

  return RC::SUCCESS;
}

RC LogicalPlanGenerator::create_plan(UpdateStmt *update_stmt, unique_ptr<LogicalOperator> &logical_operator)
{
  RC rc = RC::SUCCESS;

  Table *table = update_stmt->table();
  View  *view  = update_stmt->view();
  
  // 1. 为 UPDATE SET 表达式中的子查询创建逻辑算子
  rc = create_subquery_operators_for_update(update_stmt);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to create subquery operators for update. rc=%s", strrc(rc));
    return rc;
  }
  
  // 2. 创建 TableGet 或 ViewGet 算子以扫描表或视图
  unique_ptr<LogicalOperator> table_get_oper;
  if (view != nullptr) {
    // 如果是对视图的更新，创建 ViewGetLogicalOperator
    table_get_oper = make_unique<ViewGetLogicalOperator>(view);
  } else {
    // 否则创建 TableGetLogicalOperator
    table_get_oper = make_unique<TableGetLogicalOperator>(table, ReadWriteMode::READ_WRITE);
  }

  // 3. 如果有 WHERE 条件，创建 Predicate 算子
  unique_ptr<LogicalOperator> predicate_oper;
  FilterStmt *filter_stmt = update_stmt->filter_stmt();
  rc = create_plan(filter_stmt, predicate_oper);
  if (rc != RC::SUCCESS) {
    return rc;
  }

  // 4. 创建 Update 算子，传递所有待更新的字段列表
  unique_ptr<LogicalOperator> update_op(
    new UpdateLogicalOperator(table, std::move(update_stmt->update_fields()))
  );
  
  if (predicate_oper) {
    predicate_oper->add_child(std::move(table_get_oper));
    update_op->add_child(std::move(predicate_oper));
  } else {
    update_op->add_child(std::move(table_get_oper));
  }

  logical_operator = std::move(update_op);
  return rc;
}