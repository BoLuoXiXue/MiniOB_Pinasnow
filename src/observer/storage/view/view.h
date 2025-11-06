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
// Created for view support
//

#pragma once

#include "common/sys/rc.h"
#include "common/lang/string.h"
#include "common/lang/vector.h"
#include "common/lang/memory.h"
#include "sql/operator/physical_operator.h" // 为 unique_ptr<PhysicalOperator>

class Table;
class Db;
class SelectStmt;
class PhysicalOperator;

/**
 * @brief 视图类
 * @details 视图是一个虚拟表，保存视图的定义（SELECT 语句）和关联的实体表
 */
class View
{
public:
  View() = default;
  // query_expressions_ 是 unique_ptr 的 vector，会自动释放
  ~View() = default;

  /**
   * @brief 初始化视图
   * @param view_name 视图名称
   * @param column_names 视图列名列表（可选）
   * @param select_sql SELECT 语句的语法树节点
   * @param db 数据库对象
   */
  RC init(const string &view_name, const vector<string> &column_names, const SelectStmt *select_sql, Db *db);

  /**
   * @brief 获取视图名称
   */
  const string &name() const { return view_name_; }

  /**
   * @brief 获取视图的列名
   * @details 返回视图的列名列表，这些列名是在视图初始化时确定的
   */
  const vector<string> &column_names() const { return column_names_; }

  /**
   * @brief 获取视图的查询表达式列表
   * @details 返回视图定义中的所有查询表达式
   */
  const vector<unique_ptr<Expression>> &query_expressions() const { return query_expressions_; }
  
  /**
   * @brief 根据列名查找对应的 query_expression 索引
   * @return 返回索引，如果找不到返回 -1
   */
  int find_column_index(const string &column_name) const;
  
  /**
   * @brief 获取视图中第 index 个列对应的 Expression
   * @return 返回对应的 Expression 指针，如果索引无效返回 nullptr
   */
  const Expression *get_column_expression(int index) const;

  /**
   * @brief 设置视图的物理算子
   * @details 存储视图查询对应的物理执行计划
   */
  void set_physical_operator(unique_ptr<PhysicalOperator> physical_oper);

  /**
   * @brief 获取视图的物理算子
   * @details 返回视图查询对应的物理执行计划
   */
  PhysicalOperator *physical_operator() const { return physical_operator_.get(); }

  /**
   * @brief 获取视图关联的基础表
   * @details 返回视图直接依赖的表（不包含嵌套视图的表）
   */
  const vector<Table *> &base_tables() const { return base_tables_; }

  /**
   * @brief 获取视图关联的基础视图
   * @details 返回视图直接依赖的视图（不递归收集）
   */
  const vector<View *> &base_views() const { return base_views_; }

  /**
   * @brief 获取视图列到基表字段的映射
   * @details 返回视图列索引到基表字段的映射关系
   * 格式: 索引 -> {table, field_meta}，如果某列无法映射到表字段则为 {nullptr, nullptr}
   */
  const vector<pair<Table *, const FieldMeta *>> &field_mappings() const { return field_mappings_; }

  /**
   * @brief 获取指定视图列的基表字段映射
   * @param column_name 视图列名
   * @param target_table [out] 如果映射成功，返回目标表指针
   * @param field_meta [out] 如果映射成功，返回字段元数据指针
   * @return RC::SUCCESS 表示成功映射，否则返回错误码
   */
  RC get_field_mapping(const string &column_name, Table *&target_table, const FieldMeta *&field_meta) const;

  /**
   * @brief 检查视图是否可更新（通用检查）
   * @details 检查视图是否包含聚合列
   */
  bool is_updatable() const;
  
  /**
   * @brief 检查视图是否可以进行 INSERT 操作
   * @param field_names 要插入的字段名列表（如果为空，表示检查视图整体是否可插入）
   * @param target_table [out] 如果检查通过，返回目标表指针
   * @return RC::SUCCESS 表示可以插入，否则返回错误码
   */
  RC check_insertable(const vector<string> &field_names, Table *&target_table) const;
  
  /**
   * @brief 检查视图是否可以更新指定的列
   * @param column_names 要更新的列名列表
   * @param target_table [out] 如果检查通过，返回目标表指针
   * @return RC::SUCCESS 表示可以更新，否则返回错误码
   */
  RC check_updatable_columns(const vector<string> &column_names, Table *&target_table) const;
  
  /**
   * @brief 检查视图是否可以进行 DELETE 操作
   * @return RC::SUCCESS 表示可以删除，否则返回错误码
   */
  RC check_deletable() const;

private:
  string                          view_name_;             ///< 视图名称
  vector<string>                  column_names_;          ///< 视图列名列表
  vector<unique_ptr<Expression>>  query_expressions_;     ///< 视图的查询表达式列表（深拷贝）
  unique_ptr<PhysicalOperator>    physical_operator_;     ///< 视图查询的物理算子，里面存储原始的 query_expressions
  vector<Table *>                 base_tables_;           ///< 视图直接依赖的基础表（不包含嵌套视图的表）
  vector<View *>                  base_views_;            ///< 视图直接依赖的基础视图（不递归收集）
  Db                             *db_ = nullptr;          ///< 数据库对象

  // 视图列到基表字段的映射：索引 -> {表, 字段元数据}
  // 如果某列无法映射到单一表字段（如聚合列、计算列），则为 {nullptr, nullptr}
  vector<pair<Table *, const FieldMeta *>> field_mappings_;

  // 预先计算的可更新性状态
  bool has_aggregation_ = false;  ///< 是否包含聚合列
  bool has_arithmetic_ = false;    ///< 是否包含计算列
  bool is_deletable_ = false;     ///< 是否可以进行 DELETE 操作
};
