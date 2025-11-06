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

#include "storage/view/view.h"
#include "storage/db/db.h"
#include "storage/table/table.h"
#include "sql/expr/expression.h"
#include "common/log/log.h"
#include "sql/stmt/select_stmt.h"

RC View::init(const string &view_name, const vector<string> &column_names, const SelectStmt *select_sql, Db *db)
{
  if (select_sql == nullptr) {
    LOG_WARN("SELECT SQL is null");
    return RC::INVALID_ARGUMENT;
  }

  view_name_ = view_name;
  db_        = db;

  // 收集视图定义中直接依赖的表和视图（不递归）
  // 需要临时去掉 const 限定符来访问 SelectStmt 的成员
  SelectStmt *select_stmt_mut = const_cast<SelectStmt *>(select_sql);
  for (auto &table : select_stmt_mut->tables()) {
    base_tables_.push_back(table);
  }

  for (auto &view : select_stmt_mut->views()) {
    base_views_.push_back(view);
  }

  // 使用未 copy 的原始表达式来初始化视图，这种表达式保留了 name 和 alias 信息
  const auto &source_expressions = select_sql->query_expressions();

  // 如果提供了列名，验证列名数量
  if (!column_names.empty()) {
    if (column_names.size() != source_expressions.size()) {
      LOG_WARN("Column count mismatch: view has %zu columns but SELECT has %zu expressions",
               column_names.size(), source_expressions.size());
      return RC::INVALID_ARGUMENT;
    }
    column_names_ = column_names;
  } else {
    // 如果未指定列名，从 query_expressions 中提取列名
    // 优先使用 alias，若 alias 为空则使用 name
    for (const auto &expr : source_expressions) {
      string col_name;
      if (expr->alias() != nullptr && expr->alias()[0] != '\0') {
        col_name = expr->alias();
      } else if (expr->name() != nullptr && expr->name()[0] != '\0') {
        col_name = expr->name();
      } else {
        // 如果既没有 alias 也没有 name，生成一个默认名称
        col_name = "column_" + std::to_string(column_names_.size());
        LOG_WARN("Expression has no name or alias, using default: %s", col_name.c_str());
      }
      column_names_.push_back(col_name);
    }
  }

  // 将 query_expressions 中的 alias 替换为对应的视图的列名以便于 expression_tuple 中的 find_cell 匹配
  for (size_t i = 0; i < source_expressions.size(); i++) {
    const string &col_name = column_names_[i];
    source_expressions[i]->set_alias(view_name_ + "." + col_name);
  }

  // 建立视图列到基表字段的映射
  field_mappings_.resize(source_expressions.size());
  for (size_t i = 0; i < source_expressions.size(); i++) {
    const Expression *expr = source_expressions[i].get();

    // 尝试解析表达式到基表字段
    Table           *target_table = nullptr;
    const FieldMeta *field_meta   = nullptr;

    if (expr && expr->type() == ExprType::FIELD) {
      const FieldExpr *field_expr = static_cast<const FieldExpr *>(expr);

      if (field_expr->is_view_field()) {
        // 如果是视图字段，递归查找最终的基表字段，只需要递归一层，因为更深层的递归已经在源视图中处理过了
        const View *source_view    = field_expr->view();
        // 表达式对应列在视图中的列索引
        int         view_col_index = field_expr->view_column_index();

        if (source_view && view_col_index >= 0) {
          // 查找源视图的字段映射，如果映射不了，则是 nullptr
          const auto &source_mappings = source_view->field_mappings();
          if (view_col_index < static_cast<int>(source_mappings.size())) {
            target_table = source_mappings[view_col_index].first;
            field_meta   = source_mappings[view_col_index].second;
          }
        } else {
          LOG_WARN("Invalid view field expression in view '%s'", view_name_.c_str());
          return RC::INTERNAL;
        }
      } else {
        // 如果是普通表字段，直接获取
        const Field &field = field_expr->field();
        target_table       = const_cast<Table *>(field.table());
        field_meta         = field.meta();
      }
    }

    // 存储映射关系（如果无法映射则为 {nullptr, nullptr}）
    field_mappings_[i] = {target_table, field_meta};
  }

  // 检查是否包含聚合列
  has_aggregation_ = false;
  for (const auto &expr : source_expressions) {
    if (expr && expr->type() == ExprType::AGGREGATION) {
      has_aggregation_ = true;
      break;
    }
  }

  has_arithmetic_ = false;
  for (const auto &expr : source_expressions) {
    if (expr && expr->type() == ExprType::ARITHMETIC) {
      has_arithmetic_ = true;
      break;
    }
  }

  // 检查是否可以进行 DELETE 操作
  // DELETE 操作的条件：
  // 1. 不包含聚合列
  // 2. 只涉及一个表或一个可删除的视图
  is_deletable_ = false;
  if (!(has_aggregation_ || has_arithmetic_)) {
    if (base_tables_.size() == 1 && base_views_.empty()) {
      // 只依赖一个表
      is_deletable_ = true;
    } else if (base_tables_.empty() && base_views_.size() == 1) {
      // 只依赖一个视图，检查该视图是否可删除
      is_deletable_ = base_views_[0]->check_deletable() == RC::SUCCESS;
    }
  }

  // 深拷贝 query_expressions（因为原始的会被 move 到逻辑算子中），在 fieldexpr 中会用到 query_expressions 来获得视图字段的值类型和长度信息
  // 这里的拷贝会丢失 expression 的 name 和 alias 信息，但不影响视图字段的类型和长度获取
  query_expressions_.reserve(source_expressions.size());
  for (const auto &expr : source_expressions) {
    query_expressions_.push_back(expr->copy());
  }

  return RC::SUCCESS;
}

bool View::is_updatable() const
{
  // 只检查是否包含聚合列
  // 包含聚合列和计算列的视图都不可更新
  return !(has_aggregation_ || has_arithmetic_);
}

RC View::check_insertable(const vector<string> &field_names, Table *&target_table) const
{
  // 1. 首先检查是否包含聚合列
  if (has_aggregation_ || has_arithmetic_) {
    LOG_WARN("Cannot insert into view with aggregation or arithmetic");
    return RC::INVALID_ARGUMENT;
  }

  // 字段列表不应为空（若空则调用前就填充了默认值）
  if (field_names.empty()) {
    LOG_WARN("Field names list is empty");
    return RC::INVALID_ARGUMENT;
  }

  target_table = nullptr;

  // 2. 检查要插入的字段是否都能映射到同一个基表
  for (const string &field_name : field_names) {
    // 查找字段在视图中的索引
    int col_index = find_column_index(field_name);
    if (col_index < 0) {
      LOG_WARN("Field '%s' not found in view '%s'", field_name.c_str(), name().c_str());
      return RC::SCHEMA_FIELD_NOT_EXIST;
    }

    // 检查该字段的映射
    if (col_index >= static_cast<int>(field_mappings_.size())) {
      LOG_WARN("Field index out of range for '%s'", field_name.c_str());
      return RC::INTERNAL;
    }

    const auto         &mapping      = field_mappings_[col_index];
    Table              *mapped_table = mapping.first;
    const FieldMeta    *mapped_field = mapping.second;

    // 如果无法映射到基表字段，说明是计算列
    // 注意：包含计算列的视图仍然允许对能映射的列进行插入
    if (mapped_table == nullptr || mapped_field == nullptr) {
      LOG_WARN("Cannot insert into view: field '%s' is not a simple table field (may be computed)", field_name.c_str());
      return RC::INVALID_ARGUMENT;
    }

    // 检查所有字段是否属于同一个表
    if (target_table == nullptr) {
      target_table = mapped_table;
    } else if (target_table != mapped_table) {
      LOG_WARN("Cannot insert into view: field '%s' belongs to a different table", field_name.c_str());
      return RC::INVALID_ARGUMENT;
    }
  }

  if (target_table == nullptr) {
    LOG_WARN("Cannot determine target table for insert");
    return RC::INTERNAL;
  }

  return RC::SUCCESS;
}

RC View::check_updatable_columns(const vector<string> &column_names, Table *&target_table) const
{
  // 1. 首先检查是否包含聚合列
  if (has_aggregation_ || has_arithmetic_) {
    LOG_WARN("Cannot update view with aggregation or arithmetic");
    return RC::INVALID_ARGUMENT;
  }

  target_table = nullptr;

  // 2. 检查要更新的列是否都能映射到同一个基表
  for (const string &col_name : column_names) {
    // 在视图中查找该列
    int col_index = find_column_index(col_name);
    if (col_index < 0) {
      LOG_WARN("Column '%s' not found in view", col_name.c_str());
      return RC::SCHEMA_FIELD_MISSING;
    }

    // 检查该列的映射
    if (col_index >= static_cast<int>(field_mappings_.size())) {
      LOG_WARN("Column index out of range for '%s'", col_name.c_str());
      return RC::INTERNAL;
    }

    const auto         &mapping      = field_mappings_[col_index];
    Table              *mapped_table = mapping.first;
    const FieldMeta    *mapped_field = mapping.second;

    // 如果无法映射到基表字段，说明是计算列
    // 注意：包含计算列的视图仍然允许对能映射的列进行更新
    if (mapped_table == nullptr || mapped_field == nullptr) {
      LOG_WARN("Cannot update column '%s': not a simple table field (may be computed)", col_name.c_str());
      return RC::INVALID_ARGUMENT;
    }

    // 检查是否属于同一个表
    if (target_table == nullptr) {
      target_table = mapped_table;
    } else if (target_table != mapped_table) {
      LOG_WARN("Cannot update view: columns from multiple tables");
      return RC::INVALID_ARGUMENT;
    }
  }

  if (target_table == nullptr) {
    LOG_WARN("Cannot determine target table for update");
    return RC::INTERNAL;
  }

  return RC::SUCCESS;
}

RC View::check_deletable() const
{
  // 直接使用初始化时计算的结果
  if (is_deletable_) {
    return RC::SUCCESS;
  }

  // 返回错误信息，帮助诊断为什么不能删除
  if (has_aggregation_ || has_arithmetic_) {
    LOG_WARN("Cannot delete from view with aggregation or arithmetic");
    return RC::INVALID_ARGUMENT;
  }

  if (base_tables_.size() + base_views_.size() > 1) {
    LOG_WARN("Cannot delete from view: multiple base tables or views");
    return RC::INVALID_ARGUMENT;
  }

  if (!base_views_.empty() && base_views_[0]->check_deletable() != RC::SUCCESS) {
    LOG_WARN("Cannot delete from view: base view is not deletable");
    return RC::INVALID_ARGUMENT;
  }

  LOG_WARN("Cannot delete from view: unknown reason");
  return RC::INVALID_ARGUMENT;
}

void View::set_physical_operator(unique_ptr<PhysicalOperator> physical_oper)
{
  physical_operator_ = std::move(physical_oper);
}

int View::find_column_index(const string &column_name) const
{
  for (size_t i = 0; i < column_names_.size(); i++) {
    if (column_names_[i] == column_name) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

const Expression *View::get_column_expression(int index) const
{
  if (index < 0 || index >= static_cast<int>(query_expressions_.size())) {
    return nullptr;
  }

  return query_expressions_[index].get();
}

RC View::get_field_mapping(const string &column_name, Table *&target_table, const FieldMeta *&field_meta) const
{
  // 查找列索引
  int col_index = find_column_index(column_name);
  if (col_index < 0) {
    LOG_WARN("Column '%s' not found in view '%s'", column_name.c_str(), name().c_str());
    return RC::SCHEMA_FIELD_NOT_EXIST;
  }

  // 检查映射是否有效
  if (col_index >= static_cast<int>(field_mappings_.size())) {
    LOG_WARN("Column index out of range for '%s'", column_name.c_str());
    return RC::INTERNAL;
  }

  const auto &mapping = field_mappings_[col_index];
  target_table        = mapping.first;
  field_meta          = mapping.second;

  // 检查映射是否有效
  if (target_table == nullptr || field_meta == nullptr) {
    LOG_WARN("Column '%s' cannot be mapped to a table field", column_name.c_str());
    return RC::INVALID_ARGUMENT;
  }

  return RC::SUCCESS;
}
