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
// Created by Wangyunlai on 2024/05/29.
//

#include "common/log/log.h"
#include "common/lang/string.h"
#include "common/lang/ranges.h"
#include "sql/parser/expression_binder.h"
#include "sql/expr/expression_iterator.h"
#include "sql/stmt/select_stmt.h"
#include "sql/stmt/filter_stmt.h"
#include "storage/view/view.h"
#include "sql/expr/expr_match_against.h"

using namespace common;

Table *BinderContext::find_table(const char *table_name) const
{
  // 若传入的 table_name 是别名，则替换为真实表名
  if(table_alias_map_.count(string(table_name))) {
    table_name = table_alias_map_.at(string(table_name)).c_str();
  }

  // 定义查找谓词，会捕获 table_name 参数
  auto pred = [table_name](Table *table) {
    // 不区分大小写的字符串比较
    return 0 == strcasecmp(table_name, table->name());
  };

  auto iter = ranges::find_if(query_tables_, pred);
  if (iter == query_tables_.end()) {
    return nullptr;
  }
  return *iter;
}

View *BinderContext::find_view(const char *view_name) const
{
  // 若传入的 view_name 是别名，则替换为真实视图名
  if(view_alias_map_.count(string(view_name))) {
    view_name = view_alias_map_.at(string(view_name)).c_str();
  }

  // 定义查找谓词，会捕获 view_name 参数
  auto pred = [view_name](View *view) {
    // 不区分大小写的字符串比较
    return 0 == strcasecmp(view_name, view->name().c_str());
  };

  auto iter = ranges::find_if(query_views_, pred);
  if (iter == query_views_.end()) {
    return nullptr;
  }
  return *iter;
}

////////////////////////////////////////////////////////////////////////////////
static void wildcard_fields(Table *table, vector<unique_ptr<Expression>> &expressions)
{
  const TableMeta &table_meta = table->table_meta();
  const int        field_num  = table_meta.field_num();
  for (int i = table_meta.sys_field_num(); i < field_num; i++) {
    Field      field(table, table_meta.field(i));
    FieldExpr *field_expr = new FieldExpr(field);
    field_expr->set_name(field.field_name());
    expressions.emplace_back(field_expr);
  }
}

RC ExpressionBinder::bind_expression(unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &bound_expressions)
{
  if (nullptr == expr) {
    return RC::SUCCESS;
  }

  switch (expr->type()) {
    case ExprType::STAR: {
      return bind_star_expression(expr, bound_expressions);
    } break;

    case ExprType::UNBOUND_FIELD: {
      return bind_unbound_field_expression(expr, bound_expressions);
    } break;

    case ExprType::UNBOUND_AGGREGATION: {
      return bind_aggregate_expression(expr, bound_expressions);
    } break;

    case ExprType::MATCH_AGAINST: {
      return bind_match_against_expression(expr, bound_expressions);
    } break;

    case ExprType::TOKENIZE: {
      return bind_tokenize_expression(expr, bound_expressions);
    } break;

    case ExprType::UNBOUND_SUBQUERY: {
      return bind_subquery_expression(expr, bound_expressions);
    } break;

    case ExprType::FIELD: {
      return bind_field_expression(expr, bound_expressions);
    } break;

    case ExprType::VALUE: {
      return bind_value_expression(expr, bound_expressions);
    } break;

    case ExprType::VALUE_LIST: {
      // 值列表表达式不需要绑定，直接添加到结果中
      return bind_valuelist_expression(expr, bound_expressions);
    } break;

    case ExprType::CAST: {
      return bind_cast_expression(expr, bound_expressions);
    } break;

    case ExprType::COMPARISON: {
      return bind_comparison_expression(expr, bound_expressions);
    } break;

    case ExprType::CONJUNCTION: {
      return bind_conjunction_expression(expr, bound_expressions);
    } break;

    case ExprType::ARITHMETIC: {
      return bind_arithmetic_expression(expr, bound_expressions);
    } break;

    case ExprType::AGGREGATION: {
      ASSERT(false, "shouldn't be here");
    } break;

    case ExprType::FUNCTION: {
      return bind_function_expression(expr, bound_expressions);
    } break;

    default: {
      LOG_WARN("unknown expression type: %d", static_cast<int>(expr->type()));
      return RC::INTERNAL;
    }
  }
  return RC::INTERNAL;
}

RC ExpressionBinder::bind_star_expression(
    unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &bound_expressions)
{
  if (nullptr == expr) {
    return RC::SUCCESS;
  }

  if (expr->alias() && strlen(expr->alias()) > 0){
    LOG_INFO("starexpr can't have alias");
    return RC::INVALID_ARGUMENT;
  }

  auto star_expr = static_cast<StarExpr *>(expr.get());

  vector<Table *> tables_to_wildcard;
  vector<View *> views_to_wildcard;

  const char *relation_name = star_expr->table_name();
  if (!is_blank(relation_name) && 0 != strcmp(relation_name, "*")) {
    // 尝试查找表
    Table *table = context_.find_table(relation_name);
    if (table != nullptr) {
      tables_to_wildcard.push_back(table);
    } else {
      // 尝试查找视图
      View *view = context_.find_view(relation_name);
      if (view != nullptr) {
        views_to_wildcard.push_back(view);
      } else {
        LOG_INFO("no such table or view in from list: %s", relation_name);
        return RC::SCHEMA_TABLE_NOT_EXIST;
      }
    }
  } else {
    // 展开所有表和视图
    const vector<Table *> &all_tables = context_.query_tables();
    tables_to_wildcard.insert(tables_to_wildcard.end(), all_tables.begin(), all_tables.end());
    
    const vector<View *> &all_views = context_.query_views();
    views_to_wildcard.insert(views_to_wildcard.end(), all_views.begin(), all_views.end());
  }

  // 处理表的通配符
  for (Table *table : tables_to_wildcard) {
    wildcard_fields(table, bound_expressions);
  }

  // 处理表别名
  for (const auto &pair : context_.table_alias_map()) {
    const string &alias = pair.first;
    const string &real_name = pair.second;

    // 查找刚才添加的字段，设置表别名
    for (const auto &expr_ptr : bound_expressions) {
      if (expr_ptr->type() == ExprType::FIELD) {
        auto field_expr = static_cast<FieldExpr *>(expr_ptr.get());
        const char *table_name = field_expr->table_name();
        if (table_name != nullptr && 0 == strcasecmp(table_name, real_name.c_str())) {
          field_expr->set_table_alias(alias);
        }
      }
    }
  }
  
  // 处理视图的通配符
  for (View *view : views_to_wildcard) {
    const vector<string> &column_names = view->column_names();
    for (size_t i = 0; i < column_names.size(); i++) {
      FieldExpr *field_expr = new FieldExpr(view, static_cast<int>(i), column_names[i]);
      field_expr->set_name(column_names[i]);
      bound_expressions.emplace_back(field_expr);
    }
  }

  // 处理视图别名
  for (const auto &pair : context_.view_alias_map()) {
    const string &alias = pair.first;
    const string &real_name = pair.second;

    // 查找刚才添加的字段，设置视图别名
    for (const auto &expr_ptr : bound_expressions) {
      if (expr_ptr->type() == ExprType::FIELD) {
        auto field_expr = static_cast<FieldExpr *>(expr_ptr.get());
        if (field_expr->is_view_field()) {
          const View *view = field_expr->view();
          if (view != nullptr && 0 == strcasecmp(view->name().c_str(), real_name.c_str())) {
            // 暂时不进行设置
            if (alias.size() > 0) {
              // field_expr->set_table_alias(alias);
              LOG_WARN("view alias not set yet");
            }
          }
        }
      }
    }
  }

  return RC::SUCCESS;
}

RC ExpressionBinder::bind_unbound_field_expression(
    unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &bound_expressions)
{
  if (nullptr == expr) {
    return RC::SUCCESS;
  }

  auto unbound_field_expr = static_cast<UnboundFieldExpr *>(expr.get());

  const char *table_name = unbound_field_expr->table_name();
  const char *field_name = unbound_field_expr->field_name();

  // 步骤 1: 检查 ORDER BY 是否引用了 SELECT 列表中的别名
  if (is_blank(table_name) && context_.get_select_expressions() != nullptr) {
    for (const auto& select_expr : *context_.get_select_expressions()) {
      
      const char* alias = select_expr->alias();
      
      // 使用 C 风格字符串检查
      // 检查 alias 指针是否有效、是否非空，并进行不区分大小写的比较
      if (alias != nullptr && alias[0] != '\0' && 0 == strcasecmp(field_name, alias)) {
        // 找到了!
        // 将它移动到 bound_expressions 并返回成功
        bound_expressions.emplace_back(std::move(expr));
        return RC::SUCCESS;
      }
    }
  }

  // 先尝试查找表
  Table *table = nullptr;
  View *view = nullptr;
  string original_table_name;  // 保存用户输入的原始表名或视图名（可能是别名）
  
  if (is_blank(table_name)) {
    // 从 query_tables 中按顺序查找该字段，外来的 table 会在 query_tables 的后面，所以这里优先使用本查询的 table
    for (Table *t : context_.query_tables()) {
      const FieldMeta *field_meta = t->table_meta().field(field_name);
      if (field_meta != nullptr) {
        table = t;
        break;
      }
    }
    
    // 如果在表中没有找到，再从 query_views 中按顺序查找该字段
    if (table == nullptr) {
      for (View *v : context_.query_views()) {
        int column_index = v->find_column_index(field_name);
        if (column_index >= 0) {
          view = v;
          break;
        }
      }
    }
    
    // 如果在表和视图中都没有找到该字段
    if (table == nullptr && view == nullptr) {
      LOG_INFO("no such field in any table or view: %s", field_name);
      return RC::SCHEMA_FIELD_MISSING;
    }

    if(table != nullptr) {
      // 查看找到的表有没有别名
      for (const auto &pair : context_.table_alias_map()) {
        if (0 == strcasecmp(pair.second.c_str(), table->name())) {
          original_table_name = pair.first;  // 使用别名
          break;
        }
      }
    } else if(view != nullptr) {
      // 查看找到的视图有没有别名
      for (const auto &pair : context_.view_alias_map()) {
        if (0 == strcasecmp(pair.second.c_str(), view->name().c_str())) {
          original_table_name = pair.first;  // 使用别名
          break;
        }
      }
    }
  } else {
    // 保存原始表或者视图名（可能是别名）
    original_table_name = table_name;
    
    // 先尝试查找表
    table = context_.find_table(table_name);
    if (nullptr == table) {
      // 如果不是表，尝试查找视图
      view = context_.find_view(table_name);
      if (nullptr == view) {
        LOG_INFO("no such table or view in from list: %s", table_name);
        return RC::SCHEMA_TABLE_NOT_EXIST;
      }
    }
  }

  // 处理通配符 *
  if (0 == strcmp(field_name, "*")) {
    if (table != nullptr) {
      size_t start_index = bound_expressions.size();  // 记录开始位置
      wildcard_fields(table, bound_expressions);
      // 为通配符展开的所有字段设置表别名（如果原始使用了别名）
      if (!original_table_name.empty() && original_table_name != table->name()) {
        for (size_t i = start_index; i < bound_expressions.size(); ++i) {
          if (bound_expressions[i]->type() == ExprType::FIELD) {
            auto field_expr = static_cast<FieldExpr *>(bound_expressions[i].get());
            field_expr->set_table_alias(original_table_name);
          }
        }
      }
    } else if (view != nullptr) {
      // 处理视图的通配符：展开视图的所有列
      size_t start_index = bound_expressions.size();  // 记录开始位置
      const vector<string> &column_names = view->column_names();
      for (size_t i = 0; i < column_names.size(); i++) {
        FieldExpr *field_expr = new FieldExpr(view, static_cast<int>(i), column_names[i]);
        field_expr->set_name(column_names[i]);
        field_expr->set_alias("");  // 通配符展开的字段没有别名
        bound_expressions.emplace_back(field_expr);
      }
      // 为通配符展开的所有字段设置视图别名（如果原始使用了别名）
      if (!original_table_name.empty() && original_table_name != view->name()) {
        for (size_t i = start_index; i < bound_expressions.size(); ++i) {
          if (bound_expressions[i]->type() == ExprType::FIELD) {
        auto field_expr = static_cast<FieldExpr *>(bound_expressions[i].get());
        field_expr->set_table_alias(original_table_name);
          }
        }
      }
    }
  } else {
    // 处理具体字段
    if (table != nullptr) {
      const FieldMeta *field_meta = table->table_meta().field(field_name);
      if (nullptr == field_meta) {
        LOG_INFO("no such field in table: %s.%s", table_name, field_name);
        return RC::SCHEMA_FIELD_MISSING;
      }

      Field      field(table, field_meta);
      FieldExpr *field_expr = new FieldExpr(field);
      field_expr->set_name(field_name);
      field_expr->set_alias(expr->alias());
      
      // 如果原始使用了别名（即 original_table_name 不等于真实表名），则保存别名
      if (!original_table_name.empty() && original_table_name != table->name()) {
        field_expr->set_table_alias(original_table_name);
      }
      
      bound_expressions.emplace_back(field_expr);
    } else if (view != nullptr) {
      // 在视图中查找字段
      int column_index = view->find_column_index(field_name);
      if (column_index < 0) {
        LOG_INFO("no such field in view: %s.%s", table_name, field_name);
        return RC::SCHEMA_FIELD_MISSING;
      }

      FieldExpr *field_expr = new FieldExpr(view, column_index, field_name);
      field_expr->set_name(field_name);
      field_expr->set_alias(expr->alias());
      
      // 如果原始使用了别名（即 original_table_name 不等于真实视图名），则保存别名
      if (!original_table_name.empty() && original_table_name != view->name()) {
        // field_expr->set_table_alias(original_table_name);
        // 暂时不进行设置
        LOG_WARN("view alias not set yet");
      }
      
      bound_expressions.emplace_back(field_expr);
    }
  }

  return RC::SUCCESS;
}

RC ExpressionBinder::bind_field_expression(
    unique_ptr<Expression> &field_expr, vector<unique_ptr<Expression>> &bound_expressions)
{
  bound_expressions.emplace_back(std::move(field_expr));
  return RC::SUCCESS;
}

RC ExpressionBinder::bind_value_expression(
    unique_ptr<Expression> &value_expr, vector<unique_ptr<Expression>> &bound_expressions)
{
  bound_expressions.emplace_back(std::move(value_expr));
  return RC::SUCCESS;
}

RC ExpressionBinder::bind_cast_expression(
    unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &bound_expressions)
{
  if (nullptr == expr) {
    return RC::SUCCESS;
  }

  auto cast_expr = static_cast<CastExpr *>(expr.get());

  vector<unique_ptr<Expression>> child_bound_expressions;
  unique_ptr<Expression>        &child_expr = cast_expr->child();

  RC rc = bind_expression(child_expr, child_bound_expressions);
  if (rc != RC::SUCCESS) {
    return rc;
  }

  if (child_bound_expressions.size() != 1) {
    LOG_WARN("invalid children number of cast expression: %d", child_bound_expressions.size());
    return RC::INVALID_ARGUMENT;
  }

  unique_ptr<Expression> &child = child_bound_expressions[0];
  if (child.get() == child_expr.get()) {
    return RC::SUCCESS;
  }

  child_expr.reset(child.release());
  bound_expressions.emplace_back(std::move(expr));
  return RC::SUCCESS;
}

RC ExpressionBinder::bind_comparison_expression(
    unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &bound_expressions)
{
  if (nullptr == expr) {
    return RC::SUCCESS;
  }

  auto comparison_expr = static_cast<ComparisonExpr *>(expr.get());

  vector<unique_ptr<Expression>> child_bound_expressions;
  unique_ptr<Expression>        &left_expr  = comparison_expr->left();
  unique_ptr<Expression>        &right_expr = comparison_expr->right();

  RC rc = bind_expression(left_expr, child_bound_expressions);
  if (rc != RC::SUCCESS) {
    return rc;
  }

  if (child_bound_expressions.size() != 1) {
    LOG_WARN("invalid left children number of comparison expression: %d", child_bound_expressions.size());
    return RC::INVALID_ARGUMENT;
  }

  unique_ptr<Expression> &left = child_bound_expressions[0];
  if (left.get() != left_expr.get()) {
    left_expr.reset(left.release());
  }

  child_bound_expressions.clear();
  rc = bind_expression(right_expr, child_bound_expressions);
  if (rc != RC::SUCCESS) {
    return rc;
  }

  if (child_bound_expressions.size() != 1) {
    LOG_WARN("invalid right children number of comparison expression: %d", child_bound_expressions.size());
    return RC::INVALID_ARGUMENT;
  }

  unique_ptr<Expression> &right = child_bound_expressions[0];
  if (right.get() != right_expr.get()) {
    right_expr.reset(right.release());
  }

  bound_expressions.emplace_back(std::move(expr));
  return RC::SUCCESS;
}

RC ExpressionBinder::bind_conjunction_expression(
    unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &bound_expressions)
{
  if (nullptr == expr) {
    return RC::SUCCESS;
  }

  auto conjunction_expr = static_cast<ConjunctionExpr *>(expr.get());

  vector<unique_ptr<Expression>>  child_bound_expressions;
  vector<unique_ptr<Expression>> &children = conjunction_expr->children();

  for (unique_ptr<Expression> &child_expr : children) {
    child_bound_expressions.clear();

    RC rc = bind_expression(child_expr, child_bound_expressions);
    if (rc != RC::SUCCESS) {
      return rc;
    }

    if (child_bound_expressions.size() != 1) {
      LOG_WARN("invalid children number of conjunction expression: %d", child_bound_expressions.size());
      return RC::INVALID_ARGUMENT;
    }

    unique_ptr<Expression> &child = child_bound_expressions[0];
    if (child.get() != child_expr.get()) {
      child_expr.reset(child.release());
    }
  }

  bound_expressions.emplace_back(std::move(expr));

  return RC::SUCCESS;
}

RC ExpressionBinder::bind_arithmetic_expression(
    unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &bound_expressions)
{
  if (nullptr == expr) {
    return RC::SUCCESS;
  }

  auto arithmetic_expr = static_cast<ArithmeticExpr *>(expr.get());

  vector<unique_ptr<Expression>> child_bound_expressions;
  unique_ptr<Expression>        &left_expr  = arithmetic_expr->left();
  unique_ptr<Expression>        &right_expr = arithmetic_expr->right();

  RC rc = bind_expression(left_expr, child_bound_expressions);
  if (OB_FAIL(rc)) {
    return rc;
  }

  if (child_bound_expressions.size() != 1) {
    LOG_WARN("invalid left children number of comparison expression: %d", child_bound_expressions.size());
    return RC::INVALID_ARGUMENT;
  }

  unique_ptr<Expression> &left = child_bound_expressions[0];
  if (left.get() != left_expr.get()) {
    left_expr.reset(left.release());
  }

  child_bound_expressions.clear();
  // 若 right_expr 非空，则会把 right_expr move 到 child_bound_expressions 中，余下的指针为空，所以不能把 right_expr 为空的判断放在最外层
  rc = bind_expression(right_expr, child_bound_expressions);
  if (OB_FAIL(rc)) {
    return rc;
  }

  // 放在最外层判断是不正确的，需要放在内层判断
  // if (right_expr != nullptr) {
  if (child_bound_expressions.size() != 1) {
    // 算术表达式可能是单目运算符，因此右子表达式可能为空，如果是因为这个原因导致数量不为1，则不报错
    if (right_expr != nullptr) {
      LOG_WARN("invalid right children number of comparison expression: %d", child_bound_expressions.size());
      return RC::INVALID_ARGUMENT;
    }
  }
  unique_ptr<Expression> &right = child_bound_expressions[0];
  if (right.get() != right_expr.get()) {
    right_expr.reset(right.release());
  }
  
  bound_expressions.emplace_back(std::move(expr));
  return RC::SUCCESS;
}

RC check_aggregate_expression(AggregateExpr &expression)
{
  // 必须有一个子表达式
  Expression *child_expression = expression.child().get();
  if (nullptr == child_expression) {
    LOG_WARN("child expression of aggregate expression is null");
    return RC::INVALID_ARGUMENT;
  }

  // 校验数据类型与聚合类型是否匹配
  AggregateExpr::Type aggregate_type   = expression.aggregate_type();
  AttrType            child_value_type = child_expression->value_type();
  switch (aggregate_type) {
    case AggregateExpr::Type::SUM:
    case AggregateExpr::Type::AVG: {
      // 仅支持数值类型
      if (!is_numerical_type(child_value_type)) {
        LOG_WARN("invalid child value type for aggregate expression: %d", static_cast<int>(child_value_type));
        return RC::INVALID_ARGUMENT;
      }
    } break;

    case AggregateExpr::Type::COUNT:
    case AggregateExpr::Type::MAX:
    case AggregateExpr::Type::MIN: {
      // 任何类型都支持，包括字符串、日期等
    } break;
  }

  // 子表达式中不能再包含聚合表达式
  function<RC(unique_ptr<Expression> &)> check_aggregate_expr = [&](unique_ptr<Expression> &expr) -> RC {
    RC rc = RC::SUCCESS;
    if (expr->type() == ExprType::AGGREGATION) {
      LOG_WARN("aggregate expression cannot be nested");
      return RC::INVALID_ARGUMENT;
    }
    rc = ExpressionIterator::iterate_child_expr(*expr, check_aggregate_expr);
    return rc;
  };

  RC rc = ExpressionIterator::iterate_child_expr(expression, check_aggregate_expr);

  return rc;
}

RC ExpressionBinder::bind_aggregate_expression(
    unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &bound_expressions)
{
  if (nullptr == expr) {
    return RC::SUCCESS;
  }

  auto                unbound_aggregate_expr = static_cast<UnboundAggregateExpr *>(expr.get());
  const char         *aggregate_name         = unbound_aggregate_expr->aggregate_name();
  AggregateExpr::Type aggregate_type;
  // 首先将聚合函数名称转换为聚合类型枚举值，不匹配的话报错
  RC                  rc = AggregateExpr::type_from_string(aggregate_name, aggregate_type);
  if (OB_FAIL(rc)) {
    LOG_WARN("invalid aggregate name: %s", aggregate_name);
    return rc;
  }

  unique_ptr<Expression>        &child_expr = unbound_aggregate_expr->child();
  vector<unique_ptr<Expression>> child_bound_expressions;

  // 特殊处理 COUNT(*) 的情况，将其转换为 COUNT(1)。COUNT(*) 表示统计行数，不会收到 NULL 的影响，COUNT（常量表达式）应当和 COUNT(*) 行为一致
  if (child_expr->type() == ExprType::STAR && aggregate_type == AggregateExpr::Type::COUNT) {
    ValueExpr *value_expr = new ValueExpr(Value(1));
    child_expr.reset(value_expr);
  } else {
    rc = bind_expression(child_expr, child_bound_expressions);
    if (OB_FAIL(rc)) {
      return rc;
    }

    if (child_bound_expressions.size() != 1) {
      LOG_WARN("invalid children number of aggregate expression: %d", child_bound_expressions.size());
      return RC::INVALID_ARGUMENT;
    }

    if (child_bound_expressions[0].get() != child_expr.get()) {
      child_expr.reset(child_bound_expressions[0].release());
    }
  }

  auto aggregate_expr = make_unique<AggregateExpr>(aggregate_type, std::move(child_expr));
  aggregate_expr->set_name(unbound_aggregate_expr->name());
  aggregate_expr->set_alias(unbound_aggregate_expr->alias());
  // 检查聚合表达式是否合法
  rc = check_aggregate_expression(*aggregate_expr);
  if (OB_FAIL(rc)) {
    return rc;
  }

  bound_expressions.emplace_back(std::move(aggregate_expr));
  return RC::SUCCESS;
}

/**
 * @brief 绑定子查询表达式
 * @details 将 UnboundSubQueryExpr 转换为 SubQueryExpr，并进行必要的检查
 */
RC ExpressionBinder::bind_subquery_expression(
    unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &bound_expressions)
{
  if (nullptr == expr) {
    return RC::SUCCESS;
  }

  // 检查数据库指针
  if (nullptr == context_.get_db()) {
    LOG_WARN("database pointer is null when binding subquery");
    return RC::INTERNAL;
  }

  auto unbound_subquery_expr = static_cast<UnboundSubQueryExpr *>(expr.get());

  // 1. 获取解析后的 SQL 节点
  ParsedSqlNode *parsed_node = unbound_subquery_expr->parsed_sql_node();
  if (nullptr == parsed_node) {
    LOG_WARN("parsed sql node is null in subquery expression");
    return RC::INTERNAL;
  }

  // 2. 检查是否为 SELECT 语句
  if (parsed_node->flag != SCF_SELECT) {
    LOG_WARN("subquery must be a SELECT statement");
    return RC::INVALID_ARGUMENT;
  }

  // 3. 创建子查询的 SelectStmt
  Stmt *sub_stmt = nullptr;
  RC    rc       = SelectStmt::create(context_.get_db(), parsed_node->selection, sub_stmt, &context_);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to create select statement for subquery. rc=%s", strrc(rc));
    return rc;
  }

  SelectStmt *select_stmt = static_cast<SelectStmt *>(sub_stmt);

  // 4. 创建 SubQueryExpr
  auto subquery_expr = make_unique<SubQueryExpr>(select_stmt);
  // 其实没有 name，也不会用到，但为了和其他表达式保持一致，还是设置一个 name
  subquery_expr->set_name(unbound_subquery_expr->name());

  // 5. 检测是否为关联子查询
  // 暂时先不检查，目前的想法是，无论是否是关联子查询，都将外层查询的 tuple 传入子查询中，和子查询自己的 tuple 一起构成完整的 tuple，用于字段查找
  // bool is_correlated = check_if_correlated_subquery(select_stmt, context_);
  // subquery_expr->set_correlated(is_correlated);

  bound_expressions.emplace_back(std::move(subquery_expr));
  return RC::SUCCESS;
}

// 添加函数表达式的绑定
RC ExpressionBinder::bind_function_expression(
    unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &bound_expressions)
{
  if (nullptr == expr) {
    return RC::SUCCESS;
  }

  auto function_expr = static_cast<FunctionExpr *>(expr.get());

  auto bind_child = [&](unique_ptr<Expression> &child) -> RC {
    if (!child) {
      LOG_WARN("function expression child is null");
      return RC::INVALID_ARGUMENT;
    }
    vector<unique_ptr<Expression>> child_bound_expressions;
    RC rc = bind_expression(child, child_bound_expressions);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to bind child expression of function. rc=%s", strrc(rc));
      return rc;
    }

    if (child_bound_expressions.size() != 1) {
      LOG_WARN("invalid children number of function expression: %d", child_bound_expressions.size());
      return RC::INVALID_ARGUMENT;
    }

    if (child_bound_expressions[0].get() != child.get()) {
      child.reset(child_bound_expressions[0].release());
    }
    return RC::SUCCESS;
  };

  RC rc = bind_child(function_expr->child());
  if (OB_FAIL(rc)) {
    return rc;
  }

  if (function_expr->second_child()) {
    rc = bind_child(function_expr->second_child());
    if (OB_FAIL(rc)) {
      return rc;
    }
  }

  // 验证函数表达式的参数类型是否合法
  // 验证逻辑放在函数表达式的 get_value 方法中
  // rc = check_function_expression(*function_expr);
  // if (OB_FAIL(rc)) {
  //   LOG_WARN("invalid function expression. rc=%s", strrc(rc));
  //   return rc;
  // }

  bound_expressions.emplace_back(std::move(expr));
  return RC::SUCCESS;
}

RC ExpressionBinder::bind_tokenize_expression(
    unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &bound_expressions)
{
  if (nullptr == expr) {
    return RC::SUCCESS;
  }

  auto tokenize_expr = static_cast<ExprTokenize *>(expr.get());

  vector<unique_ptr<Expression>> child_bound_expressions;
  unique_ptr<Expression>        &text_expr  = tokenize_expr->text_expr();
  unique_ptr<Expression>        &parser_expr = tokenize_expr->parser_expr();

  RC rc = bind_expression(text_expr, child_bound_expressions);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to bind text expression of TOKENIZE. rc=%s", strrc(rc));
    return rc;
  }

  if (child_bound_expressions.size() != 1) {
    LOG_WARN("invalid text children number of TOKENIZE expression: %d", child_bound_expressions.size());
    return RC::INVALID_ARGUMENT;
  }

  unique_ptr<Expression> &left = child_bound_expressions[0];
  if (left.get() != text_expr.get()) {
    text_expr.reset(left.release());
  }

  child_bound_expressions.clear();
  rc = bind_expression(parser_expr, child_bound_expressions);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to bind parser expression of TOKENIZE. rc=%s", strrc(rc));
    return rc;
  }

  if (child_bound_expressions.size() != 1) {
    LOG_WARN("invalid parser children number of TOKENIZE expression: %d", child_bound_expressions.size());
    return RC::INVALID_ARGUMENT;
  }

  unique_ptr<Expression> &right = child_bound_expressions[0];
  if (right.get() != parser_expr.get()) {
    parser_expr.reset(right.release());
  }

  bound_expressions.emplace_back(std::move(expr));
  return RC::SUCCESS;
}

RC ExpressionBinder::bind_match_against_expression(
    unique_ptr<Expression> &expr, vector<unique_ptr<Expression>> &bound_expressions)
{
  if (nullptr == expr) {
    return RC::SUCCESS;
  }

  auto match_expr = static_cast<ExprMatchAgainst *>(expr.get());

  vector<unique_ptr<Expression>> child_bound_expressions;
  unique_ptr<Expression>        &column_expr = match_expr->column_expr();
  unique_ptr<Expression>        &query_expr  = match_expr->query_expr();

  // 1. 绑定列表达式
  RC rc = bind_expression(column_expr, child_bound_expressions);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to bind column expression of MATCH. rc=%s", strrc(rc));
    return rc;
  }
  if (child_bound_expressions.size() != 1 || child_bound_expressions[0]->type() != ExprType::FIELD) {
    LOG_WARN("MATCH expression only supports a single column, not expression.");
    return RC::INVALID_ARGUMENT;
  }
  if (child_bound_expressions[0].get() != column_expr.get()) {
    column_expr.reset(child_bound_expressions[0].release());
  }

  // 2. 绑定查询表达式 (必须是常量字符串)
  child_bound_expressions.clear();
  rc = bind_expression(query_expr, child_bound_expressions);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to bind query expression of AGAINST. rc=%s", strrc(rc));
    return rc;
  }
  if (child_bound_expressions.size() != 1 || child_bound_expressions[0]->type() != ExprType::VALUE) {
    LOG_WARN("AGAINST() query must be a constant string value.");
    return RC::INVALID_ARGUMENT;
  }
  if (child_bound_expressions[0].get() != query_expr.get()) {
    query_expr.reset(child_bound_expressions[0].release());
  }

  bound_expressions.emplace_back(std::move(expr));
  return RC::SUCCESS;
}

RC ExpressionBinder::bind_valuelist_expression(
    unique_ptr<Expression> &value_list_expr, vector<unique_ptr<Expression>> &bound_expressions)
{
  bound_expressions.emplace_back(std::move(value_list_expr));
  return RC::SUCCESS;
}