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

#include "sql/stmt/filter_stmt.h"
#include "common/lang/string.h"
#include "common/log/log.h"
#include "common/sys/rc.h"
#include "storage/db/db.h"
#include "storage/table/table.h"
// 引入表达式绑定
#include "sql/parser/expression_binder.h"

FilterStmt::~FilterStmt()
{
  for (FilterUnit *unit : filter_units_) {
    delete unit;
  }
  filter_units_.clear();
}

RC FilterStmt::create(Db *db, Table *default_table, vector<pair<RelationWithAlias, Table *>> *tables,
    ConditionSqlNode *conditions, int condition_num, FilterStmt *&stmt, BinderContext *outer_context, bool is_having)
{
  RC rc = RC::SUCCESS;
  stmt  = nullptr;

  // 检查是否所有条件都是 AND 或者都是 OR 连接
  bool is_and = false;
  bool is_or  = false;

  FilterStmt *tmp_stmt = new FilterStmt();
  for (int i = 0; i < condition_num; i++) {
    // 检查连接词一致性，条件的连接词为 NULLCONJ 不参与检查
    if( conditions[i].conjunction != ConditionConjunction::NULLCONJ) {
      if (is_and == false && is_or == false) {
        is_and = (conditions[i].conjunction == ConditionConjunction::AND);
        is_or = (conditions[i].conjunction == ConditionConjunction::OR);
      } else if (is_and && conditions[i].conjunction == ConditionConjunction::OR) {
        LOG_WARN("mixed condition conjunctions are not supported. condition index=%d", i);
        delete tmp_stmt;
        return RC::INVALID_ARGUMENT;
      }
      else if (is_or && conditions[i].conjunction == ConditionConjunction::AND) {
        LOG_WARN("mixed condition conjunctions are not supported. condition index=%d", i);
        delete tmp_stmt;
        return RC::INVALID_ARGUMENT;
      }
    }

    FilterUnit *filter_unit = nullptr;

    rc = create_filter_unit(db, default_table, tables, conditions[i], filter_unit, outer_context, is_having);
    if (rc != RC::SUCCESS) {
      delete tmp_stmt;
      LOG_WARN("failed to create filter unit. condition index=%d", i);
      return rc;
    }
    tmp_stmt->filter_units_.push_back(filter_unit);
  }
  // 设置整个条件语句的连接类型，若两个都为 false，说明条件应该全是 join 条件，默认给 AND 即可
  tmp_stmt->conjunction_ = is_and ? ConditionConjunction::AND : is_or ? ConditionConjunction::OR : ConditionConjunction::AND;
  stmt = tmp_stmt;
  return rc;
}

// 使用表达式绑定来获取字段所属的表和字段元信息，替代此函数
// RC get_table_and_field(Db *db, Table *default_table, unordered_map<string, Table *> *tables,
//     const RelAttrSqlNode &attr, Table *&table, const FieldMeta *&field)
// {
//   if (common::is_blank(attr.relation_name.c_str())) {
//     // 条件字段中，没有指定表名，使用默认表
//     // 注意，目前的实现中，只有单表查询才能省略字段的表名，否则是错误的（可见 expression_binder.cpp 中 unbound_field_expr 的处理），所以这里新增一个判断
//     if(tables->size() > 1) {
//       LOG_INFO("cannot determine table for attribute in filter: %s", attr.attribute_name.c_str());
//       return RC::SCHEMA_TABLE_NOT_EXIST;
//     }
//     table = default_table;

//   } else if (nullptr != tables) {
//     // 指定了表名，并且提供了表名到表的映射，从映射中查找对应的表
//     auto iter = tables->find(attr.relation_name);
//     if (iter != tables->end()) {
//       table = iter->second;
//     }
//   } else {
//     // 情况3：指定了表名，但没有提供表映射，直接从数据库查找
//     table = db->find_table(attr.relation_name.c_str());
//   }
//   if (nullptr == table) {
//     LOG_WARN("No such table: attr.relation_name: %s", attr.relation_name.c_str());
//     return RC::SCHEMA_TABLE_NOT_EXIST;
//   }

//   field = table->table_meta().field(attr.attribute_name.c_str());
//   if (nullptr == field) {
//     LOG_WARN("no such field in table: table %s, field %s", table->name(), attr.attribute_name.c_str());
//     table = nullptr;
//     return RC::SCHEMA_FIELD_NOT_EXIST;
//   }

//   return RC::SUCCESS;
// }

RC FilterStmt::create_filter_unit(Db *db, Table *default_table, vector<pair<RelationWithAlias, Table *>> *tables, ConditionSqlNode &condition, FilterUnit *&filter_unit, BinderContext *outer_context, bool is_having)
{
  RC rc = RC::SUCCESS;

  // 检查比较操作符是否合法
  CompOp comp = condition.comp;
  if (comp < EQUAL_TO || comp >= NO_OP) {
    LOG_WARN("invalid compare operator : %d", comp);
    return RC::INVALID_ARGUMENT;
  }

  // 检查表达式是否存在，左表达式允许为空（比如 exists 子查询）
  if (!condition.right_expr) {
    LOG_WARN("right expression is null");
    return RC::INVALID_ARGUMENT;
  }

  filter_unit = new FilterUnit;
  filter_unit->set_comp(comp);
  filter_unit->set_conjunction(condition.conjunction);

  // 创建 BinderContext 用于绑定表达式
  BinderContext binder_context;

  // 添加所有表/视图到绑定上下文
  if (tables != nullptr) {
    for (auto &table_pair : *tables) {
      const string &relation_name = table_pair.first.relation_name;
      Table *table = table_pair.second;
      
      // 检查 relation_name 是否是视图
      View *view = db->find_view(relation_name.c_str());
      if (view != nullptr) {
        // 如果是视图,添加视图而不是表
        binder_context.add_view(view);
        if (!table_pair.first.alias_name.empty()) {
          binder_context.add_view_alias(relation_name, table_pair.first.alias_name);
        }
      } else {
        // 否则添加表
        binder_context.add_table(table);
        if (!table_pair.first.alias_name.empty()) {
          binder_context.add_table_alias(relation_name, table_pair.first.alias_name);
        }
      }
    }
  } else if (default_table != nullptr) {
    binder_context.add_table(default_table);
  }

  if (outer_context != nullptr) {
    // 在有子查询的情况下，子查询中会传入外层上下文，此时继承外层上下文中的表信息
    for (Table *table : outer_context->query_tables()) {
      binder_context.add_table(table);
    }
    for (const auto &alias_pair : outer_context->table_alias_map()) {
      rc = binder_context.add_table_alias(alias_pair.second, alias_pair.first, true);
    }
    for (View *view : outer_context->query_views()) {
      binder_context.add_view(view);
    }
    for (const auto &alias_pair : outer_context->view_alias_map()) {
      rc = binder_context.add_view_alias(alias_pair.second, alias_pair.first, true);
    }
    if(rc != RC::SUCCESS) {
      LOG_WARN("failed to add table/view alias from outer context. rc=%s", strrc(rc));
      delete filter_unit;
      return rc;
    }
  }

  binder_context.set_db(db);
  ExpressionBinder expression_binder(binder_context);

  // 绑定左表达式
  vector<unique_ptr<Expression>> bound_left_expressions;
  
  // 子查询中 exists 语句可能没有左表达式，这里需要注意
  if (condition.left_expr != nullptr) {
    // 除 having 外条件中不允许出现聚合表达式
    if(condition.left_expr->type() == ExprType::UNBOUND_AGGREGATION && !is_having) {
      LOG_WARN("aggregation expression is not allowed in where clause");
      delete filter_unit;
      return RC::INVALID_ARGUMENT;
    }
  }
  // 取消使用 copy，因为 copy 可能出问题
  unique_ptr<Expression> &left_expr = condition.left_expr;
  rc = expression_binder.bind_expression(left_expr, bound_left_expressions);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to bind left expression. rc=%s", strrc(rc));
    delete filter_unit;
    return rc;
  }

  // 可有可无的检测
  if (left_expr != nullptr && bound_left_expressions.size() != 1) {
    LOG_WARN("invalid left expression. bound expression size=%d", bound_left_expressions.size());
    delete filter_unit;
    return RC::INVALID_ARGUMENT;
  }

  // 绑定右表达式
  vector<unique_ptr<Expression>> bound_right_expressions;
  if (condition.right_expr != nullptr) {
    if(condition.right_expr->type() == ExprType::UNBOUND_AGGREGATION && !is_having) {
      LOG_WARN("aggregation expression is not allowed in where clause");
      delete filter_unit;
      return RC::INVALID_ARGUMENT;
    }
  }
  unique_ptr<Expression> &right_expr = condition.right_expr;
  rc = expression_binder.bind_expression(right_expr, bound_right_expressions);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to bind right expression. rc=%s", strrc(rc));
    delete filter_unit;
    return rc;
  }

  // 可有可无的检测
  if (right_expr != nullptr && bound_right_expressions.size() != 1) {
    LOG_WARN("invalid right expression. bound expression size=%d", bound_right_expressions.size());
    delete filter_unit;
    return RC::INVALID_ARGUMENT;
  }

  // 设置绑定后的表达式
  if( !bound_left_expressions.empty()) {
    filter_unit->set_left(std::move(bound_left_expressions[0]));
  }
  if( !bound_right_expressions.empty()) {
    filter_unit->set_right(std::move(bound_right_expressions[0]));
  }

  return RC::SUCCESS;
}
