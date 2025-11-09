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
// Created by Wangyunlai on 2022/6/6.
//

#include "sql/stmt/select_stmt.h"
#include "common/lang/string.h"
#include "common/log/log.h"
#include "sql/stmt/filter_stmt.h"
#include "storage/db/db.h"
#include "storage/table/table.h"
#include "storage/view/view.h"
#include "sql/parser/expression_binder.h"

using namespace std;
using namespace common;

SelectStmt::~SelectStmt()
{
  if (nullptr != filter_stmt_) {
    delete filter_stmt_;
    filter_stmt_ = nullptr;
  }
  // 删除 HAVING 子句的 FilterStmt
  if (nullptr != having_filter_stmt_) {
    delete having_filter_stmt_;
    having_filter_stmt_ = nullptr;
  }
}

RC SelectStmt::create(Db *db, SelectSqlNode &select_sql, Stmt *&stmt, BinderContext *outer_context)
{
  if (nullptr == db) {
    LOG_WARN("invalid argument. db is null");
    return RC::INVALID_ARGUMENT;
  }

  // 绑定上下文，用于在表达式绑定过程中存储和查找表信息，帮助将未绑定的字段名解析为具体的表字段。
  BinderContext binder_context;

    // collect tables in `from` statement
  vector<Table *>                tables;
  vector<string>                 table_aliases_; 
  vector<View *>                 views;   // 新增:记录视图
  vector<string>                 view_aliases_;
  vector<pair<RelationWithAlias, Table *>> table_alias_vec;
  for (size_t i = 0; i < select_sql.relations.size(); i++) {
    const char *table_name = select_sql.relations[i].relation_name.c_str();
    if (nullptr == table_name) {
      LOG_WARN("invalid argument. relation name is null. index=%d", i);
      return RC::INVALID_ARGUMENT;
    }

    // 首先尝试查找表
    Table *table = db->find_table(table_name);
    View  *view  = nullptr;
    
    // 如果不是表,尝试查找视图
    if (nullptr == table) {
      view = db->find_view(table_name);
      if (view != nullptr) {
        // 记录视图并添加到绑定上下文
        views.push_back(view);
        binder_context.add_view(view);
        
        // 处理视图别名
        const string &alias_name = select_sql.relations[i].alias_name;
        view_aliases_.push_back(alias_name);
        if (!alias_name.empty()) {
          RC rc = binder_context.add_view_alias(table_name, alias_name);
          if (rc != RC::SUCCESS) {
            LOG_WARN("failed to add view alias. rc=%s", strrc(rc));
            return rc;
          }
        }
        
        // 获取视图的第一个基础表(用于 table_alias_vec,FilterStmt 需要)
        const auto &base_tables = view->base_tables();
        // 若是嵌套视图，这里没有基础表，不应该报错，传给 filter 的 default_table 目前实际上没有作用
        if (base_tables.empty()) {
          LOG_WARN("view has no base tables. view=%s", table_name);
          table = nullptr;
          // 继续后续的表处理逻辑
        }
        else {
          table = base_tables[0];
        }

        // 将视图名和基础表加入 table_alias_vec,FilterStmt 会根据名字查找视图
        table_alias_vec.emplace_back(make_pair(RelationWithAlias{table_name, alias_name}, table));
        LOG_INFO("Querying view %s", table_name);
        continue;  // 跳过后续的表处理逻辑
      }
    }
    
    if (nullptr == table) {
      LOG_WARN("no such table or view. db=%s, name=%s", db->name(), table_name);
      return RC::SCHEMA_TABLE_NOT_EXIST;
    }

    // 处理普通表
    tables.push_back(table);
    binder_context.add_table(table);
    
    // 添加表别名到绑定上下文
    const string &alias_name = select_sql.relations[i].alias_name;
    table_aliases_.push_back(alias_name);
    if (!alias_name.empty()) {
      // 在该函数中校验表的别名唯一性,确保没有重复的表别名
      RC rc = binder_context.add_table_alias(table_name, alias_name);
      if (rc != RC::SUCCESS) {
        LOG_WARN("failed to add table alias. rc=%s", strrc(rc));
        return rc;
      }
    }
    
    table_alias_vec.emplace_back(make_pair(RelationWithAlias{table_name, alias_name}, table));
  }

  if (outer_context != nullptr) {
    RC rc = RC::SUCCESS;
    // 在有子查询的情况下，子查询中会传入外层上下文，此时继承外层上下文中的表信息和视图信息
    // 但是不继承表别名信息，这样各层查询的表别名互不影响，但子查询无法使用外层查询的表别名
    for (Table *table : outer_context->query_tables()) {
      binder_context.add_table(table);
    }
    for (View *view : outer_context->query_views()) {
      binder_context.add_view(view);
    }
    for(const auto &entry : outer_context->table_alias_map()) {
      rc = binder_context.add_table_alias(entry.second, entry.first, true);
    }
    for(const auto &entry : outer_context->view_alias_map()) {
      rc = binder_context.add_view_alias(entry.second, entry.first, true);
    }
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to inherit outer context aliases. rc=%s", strrc(rc));
      return rc;
    }
  }

  // collect query fields in `select` statement
  // 这里主要涉及到两个表达式：
  // 1、（UnboundFieldExpr）->（FieldExpr），
  // 2、（UnboundAggregateExpr）->（AggregateExpr）
  vector<unique_ptr<Expression>> bound_expressions;
  binder_context.set_db(db);
  ExpressionBinder expression_binder(binder_context);
  
  for (unique_ptr<Expression> &expression : select_sql.expressions) {
    RC rc = expression_binder.bind_expression(expression, bound_expressions);
    if (OB_FAIL(rc)) {
      LOG_INFO("bind expression failed. rc=%s", strrc(rc));
      return rc;
    }
  }

  // 将已绑定的 SELECT 列表（包含别名）注册到上下文中
  // 这样后续的 ORDER BY 绑定器才能看到它们
  binder_context.set_select_expressions(bound_expressions);

  // 注意这里并没有对 group by 表达式进行检查，目前的实现 group 
  // 对 group by 表达式进行绑定
  vector<unique_ptr<Expression>> group_by_expressions;
  for (unique_ptr<Expression> &expression : select_sql.group_by) {
    RC rc = expression_binder.bind_expression(expression, group_by_expressions);
    if (OB_FAIL(rc)) {
      LOG_INFO("bind expression failed. rc=%s", strrc(rc));
      return rc;
    }
  }

  // 创建 WHERE FilterStmt，这里没有做非空检查，若 conditions 为空，在 FilterStmt::create 中创建的 FilterStmt 不为空，但后续创建的 PredicateLogicalOperator 为空，会被跳过
  FilterStmt *filter_stmt = nullptr;
  // 注意：select 可能涉及多表，default_table 设为 tables 的第一个
  Table *default_table = tables.empty() ? nullptr : tables[0];
  RC rc = FilterStmt::create(db,
      default_table,
      &table_alias_vec,
      select_sql.conditions.data(),
      static_cast<int>(select_sql.conditions.size()),
      filter_stmt,
      outer_context);
  if (rc != RC::SUCCESS) {
    LOG_WARN("cannot construct filter stmt for select");
    return rc;
  }

  // 新增：处理 HAVING 子句
  FilterStmt *having_filter_stmt = nullptr;
  // 和 WHERE 的处理相同，这里也不做非空检查，Having 子句的检查在创建 group by 逻辑算子时处理
  // if (!select_sql.having_conditions.empty()) {
  rc = FilterStmt::create(db,
      default_table,
      &table_alias_vec,
      select_sql.having_conditions.data(),
      static_cast<int>(select_sql.having_conditions.size()),
      having_filter_stmt,
      outer_context,
      true);  // is_having 设置为 true
  if (rc != RC::SUCCESS) {
    LOG_WARN("cannot construct filter stmt for HAVING clause");
    // 释放已创建的资源
    if( filter_stmt != nullptr) {
      delete filter_stmt;
    }
    return rc;
  }

    // 新增：绑定 ORDER BY 表达式
  vector<OrderByNode> bound_order_by;
  for (OrderByNode &order_by_node : select_sql.order_by) {
    // 创建临时变量存储绑定后的表达式
    vector<unique_ptr<Expression>> temp_bound_expressions;
    
    // 绑定 ORDER BY 中的表达式
    RC rc = expression_binder.bind_expression(order_by_node.expr, temp_bound_expressions);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to bind order by expression. rc=%s", strrc(rc));
      // 释放已创建的资源
      if (filter_stmt != nullptr) {
        delete filter_stmt;
      }
      if (having_filter_stmt != nullptr) {
        delete having_filter_stmt;
      }
      return rc;
    }

    // 确保每个 ORDER BY Node 绑定后只有一个表达式 
    if (temp_bound_expressions.size() != 1) {
      LOG_WARN("order by expression should bind to exactly one expression, but got %d", 
               temp_bound_expressions.size());
      if (filter_stmt != nullptr) {
        delete filter_stmt;
      }
      if (having_filter_stmt != nullptr) {
        delete having_filter_stmt;
      }
      return RC::INVALID_ARGUMENT;
    }

    // 构造新的 OrderByNode
    OrderByNode bound_node;
    bound_node.expr   = std::move(temp_bound_expressions[0]);
    bound_node.is_asc = order_by_node.is_asc;

    bound_order_by.emplace_back(std::move(bound_node));
  }


  // everything alright
  SelectStmt *select_stmt = new SelectStmt();

  select_stmt->tables_.swap(tables);
  select_stmt->table_aliases_.swap(table_aliases_); // 保存表别名
  select_stmt->views_.swap(views);  // 新增：设置视图列表
  select_stmt->view_aliases_.swap(view_aliases_);  // 新增：设置视图别名
  select_stmt->query_expressions_.swap(bound_expressions);
  select_stmt->filter_stmt_ = filter_stmt; // 使用旧的成员变量
  select_stmt->having_filter_stmt_ = having_filter_stmt; // 设置 HAVING 子句的 FilterStmt
  select_stmt->group_by_.swap(group_by_expressions);
  select_stmt->order_by_.swap(bound_order_by);  // 新增：设置 ORDER BY
  select_stmt->limit_count_ = (select_sql.limit_count < 0) ? -1 : select_sql.limit_count;
  stmt                      = select_stmt;
  return RC::SUCCESS;
}