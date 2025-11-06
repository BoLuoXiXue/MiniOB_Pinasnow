#include "sql/stmt/update_stmt.h"
#include "storage/db/db.h"
#include "storage/table/table.h"
#include "storage/table/table_meta.h"
#include "storage/field/field_meta.h"
#include "storage/view/view.h"
#include "common/log/log.h"
#include "common/sys/rc.h"
#include "sql/stmt/filter_stmt.h"
#include "sql/parser/expression_binder.h"
#include "sql/expr/expression.h"

// 确保 AttrType 的字符串转换函数可用
const char *attr_type_to_string(AttrType type);

// 将构造函数移到 cpp 文件中，这样可以避免在头文件中包含过多依赖
// 旧构造函数：支持单字段更新（保留用于向后兼容）
UpdateStmt::UpdateStmt(Table *table, const FieldMeta *field, unique_ptr<Expression> value, FilterStmt *filter_stmt, View *view)
    : table_(table),
      filter_stmt_(filter_stmt),
      view_(view)
{
  UpdateFieldInfo info;
  info.field = field;
  info.value = std::move(value);
  update_fields_.push_back(std::move(info));
}

// 新构造函数：支持多字段更新
UpdateStmt::UpdateStmt(Table *table, std::vector<UpdateFieldInfo> fields, FilterStmt *filter_stmt, View *view)
    : table_(table),
      update_fields_(std::move(fields)),
      filter_stmt_(filter_stmt),
      view_(view)
{}

UpdateStmt::~UpdateStmt()
{
  if (nullptr != filter_stmt_) {
    delete filter_stmt_;
    filter_stmt_ = nullptr;
  }
}

RC UpdateStmt::create(Db *db, UpdateSqlNode &update, Stmt *&stmt)
{
  RC rc = RC::SUCCESS;
  stmt = nullptr;

  // 步骤 1: 查找并验证表或视图
  Table *table = db->find_table(update.relation_name.c_str());
  View *view = nullptr;
  
  // 如果不是表，尝试查找视图
  if (nullptr == table) {
    view = db->find_view(update.relation_name.c_str());
    if (view != nullptr) {
      // 收集要更新的列名
      vector<string> update_column_names;
      if (!update.update_list.empty()) {
        for (const auto &field_value : update.update_list) {
          update_column_names.push_back(field_value.attribute_name);
        }
      }
      
      // 检查要更新的列是否都可以更新，并获取目标表
      Table *target_table = nullptr;
      rc = view->check_updatable_columns(update_column_names, target_table);
      if (rc != RC::SUCCESS) {
        LOG_WARN("Cannot update specified columns in view", "view_name", update.relation_name.c_str());
        return rc;
      }
      
      // 使用 check_updatable_columns 返回的目标表
      table = target_table;
      LOG_INFO("Updating view %s, target table is %s", update.relation_name.c_str(), table->name());
    }
  }
  
  if (nullptr == table) {
    LOG_WARN("Table or view not found", "name", update.relation_name.c_str());
    return RC::SCHEMA_TABLE_NOT_EXIST;
  }

  const TableMeta &meta = table->table_meta();
  std::vector<UpdateFieldInfo> update_fields;

  // 创建绑定上下文,用于表达式绑定
  BinderContext binder_context;
  // 如果是视图,添加视图而不是基础表
  if (view != nullptr) {
    binder_context.add_view(view);
  } else {
    binder_context.add_table(table);
  }
  binder_context.set_db(db);
  ExpressionBinder expression_binder(binder_context);

  // 步骤 2: 处理新的 update_list（多字段）
  if (!update.update_list.empty()) {
    for (auto &field_value : update.update_list) {
      const FieldMeta *field = nullptr;
      
      // 如果是视图更新，使用视图的字段映射获取 FieldMeta
      if (view != nullptr) {
        Table *mapped_table = nullptr;
        const FieldMeta *mapped_field = nullptr;
        rc = view->get_field_mapping(field_value.attribute_name, mapped_table, mapped_field);
        if (rc != RC::SUCCESS) {
          LOG_WARN("Failed to get field mapping for view column", 
                   "column_name", field_value.attribute_name.c_str(),
                   "view_name", update.relation_name.c_str());
          return rc;
        }
        
        // 验证映射的表是否为目标表
        if (mapped_table != table) {
          LOG_WARN("Field mapping target table mismatch", 
                   "column_name", field_value.attribute_name.c_str());
          return RC::INTERNAL;
        }
        
        field = mapped_field;
      } else {
        // 直接从表的元数据获取字段
        field = meta.field(field_value.attribute_name.c_str());
        if (nullptr == field) {
          LOG_WARN("Field not found in table", "field_name", field_value.attribute_name.c_str(), 
                   "table_name", update.relation_name.c_str());
          return RC::SCHEMA_FIELD_NOT_EXIST;
        }
      }

      // 绑定表达式
      vector<unique_ptr<Expression>> bound_expressions;
      rc = expression_binder.bind_expression(field_value.value, bound_expressions);
      if (rc != RC::SUCCESS) {
        LOG_WARN("Failed to bind expression for field", "field_name", field->name());
        return rc;
      }

      // 表达式绑定后应该只有一个结果
      if (bound_expressions.size() != 1) {
        LOG_WARN("Expected one expression after binding", "actual_size", bound_expressions.size());
        return RC::INTERNAL;
      }

      unique_ptr<Expression> &bound_expr = bound_expressions[0];

      // 类型检查：如果表达式类型与字段类型不匹配，添加类型转换
      if (bound_expr->value_type() != field->type()) {
        ExprType bound_expr_type = bound_expr->type();
        // 尝试创建类型转换表达式
        unique_ptr<Expression> cast_expr(new CastExpr(std::move(bound_expr), field->type()));
        // 如果表达式是常量值，可以提前计算出值
        if (bound_expr_type == ExprType::VALUE) {
          Value val;
          rc = cast_expr->try_get_value(val);
          if (OB_FAIL(rc)) {
            LOG_WARN("failed to get value from left child. rc=%s", strrc(rc));
            return rc;
          }
          bound_expr = make_unique<ValueExpr>(val);
        } else {
          bound_expr = std::move(cast_expr);
        }
      }

      UpdateFieldInfo info;
      info.field = field;
      info.value = std::move(bound_expr);
      update_fields.push_back(std::move(info));
    }
  } else {
    LOG_WARN("No update fields specified");
    return RC::INVALID_ARGUMENT;
  }
  
  // 步骤 4: 使用 FilterStmt::create 创建 WHERE 条件
  vector<pair<RelationWithAlias, Table *>> table_alias_vec;
  // 如果是视图更新,传入视图的原始名称和基础表，后续在 FilterStmt 会根据名称找到视图
  if (view != nullptr) {
    table_alias_vec.emplace_back(make_pair(RelationWithAlias{update.relation_name, ""}, table));
  } else {
    table_alias_vec.emplace_back(make_pair(RelationWithAlias{table->name(), ""}, table));
  }

  FilterStmt *filter_stmt = nullptr;
  rc = FilterStmt::create(db, table, &table_alias_vec, update.conditions.data(),
                         static_cast<int>(update.conditions.size()), filter_stmt);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to create filter statement for update. rc=%s", strrc(rc));
    return rc;
  }

  // 步骤 5: 创建并返回UpdateStmt对象
  stmt = new (std::nothrow) UpdateStmt(table, std::move(update_fields), filter_stmt, view);
  if (nullptr == stmt) {
    rc = RC::NOMEM;
    LOG_WARN("Failed to allocate memory for UpdateStmt");
  }

  return rc;
}