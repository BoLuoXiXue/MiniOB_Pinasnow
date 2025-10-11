#include "sql/stmt/update_stmt.h"
#include "storage/db/db.h"
#include "storage/table/table.h"
#include "storage/table/table_meta.h"
#include "storage/field/field_meta.h"
#include "common/log/log.h"
#include "common/sys/rc.h"
#include "sql/parser/expression_binder.h" // <-- 引入 ExpressionBinder

// 确保 AttrType 的字符串转换函数可用
const char *attr_type_to_string(AttrType type);

RC UpdateStmt::create(Db *db, const UpdateSqlNode &update, Stmt *&stmt)
{
  RC rc = RC::SUCCESS;
  stmt = nullptr;

  // 步骤 1 & 2: 查找并验证表和列 (与之前相同)
  Table *table = db->find_table(update.relation_name.c_str());
  if (nullptr == table) {
    LOG_WARN("Table not found", "table_name", update.relation_name.c_str());
    return RC::SCHEMA_TABLE_NOT_EXIST;
  }

  const TableMeta &meta = table->table_meta();
  const FieldMeta *field = meta.field(update.attribute_name.c_str());
  if (nullptr == field) {
    LOG_WARN("Field not found in table", "field_name", update.attribute_name.c_str(), "table_name", update.relation_name.c_str());
    return RC::SCHEMA_FIELD_NOT_EXIST;
  }

  // 步骤 3: 类型检查与转换 (与之前相同)
  Value new_value = update.value;
  if (field->type() != new_value.attr_type()) {
    Value casted_value;
    casted_value.set_type(field->type());
    rc = Value::cast_to(new_value, field->type(), casted_value);
    if (RC::SUCCESS != rc) {
        LOG_WARN("Type mismatch for field", "field_name", field->name(), 
                 "expected_type", attr_type_to_string(field->type()), 
                 "actual_type", attr_type_to_string(new_value.attr_type()));
        return RC::SCHEMA_FIELD_TYPE_MISMATCH;
    }
    new_value = casted_value;
  }
  
  // 步骤 4: 解析 WHERE 条件并绑定为表达式树 (重构的核心)
  unique_ptr<Expression> where_clause = nullptr;
  if (!update.conditions.empty()) {
    // 4.1 将 ConditionSqlNode 列表转换为未绑定的表达式树
    vector<unique_ptr<Expression>> cmp_exprs;
    for (const auto& cond_sql : update.conditions) {
      unique_ptr<Expression> left(cond_sql.left_is_attr
                                  ? static_cast<Expression*>(new UnboundFieldExpr(cond_sql.left_attr.relation_name, cond_sql.left_attr.attribute_name))
                                  : static_cast<Expression*>(new ValueExpr(cond_sql.left_value)));
      unique_ptr<Expression> right(cond_sql.right_is_attr
                                   ? static_cast<Expression*>(new UnboundFieldExpr(cond_sql.right_attr.relation_name, cond_sql.right_attr.attribute_name))
                                   : static_cast<Expression*>(new ValueExpr(cond_sql.right_value)));
      cmp_exprs.emplace_back(new ComparisonExpr(cond_sql.comp, std::move(left), std::move(right)));
    }
    
    unique_ptr<Expression> unbound_expr;
    if (cmp_exprs.size() == 1) {
      unbound_expr = std::move(cmp_exprs.front());
    } else {
      unbound_expr = make_unique<ConjunctionExpr>(ConjunctionExpr::Type::AND, cmp_exprs);
    }

    // 4.2 使用 ExpressionBinder 绑定表达式
    BinderContext binder_context;
    binder_context.add_table(table);
    ExpressionBinder binder(binder_context);
    
    vector<unique_ptr<Expression>> bound_expressions;
    rc = binder.bind_expression(unbound_expr, bound_expressions);
    if (RC::SUCCESS != rc) {
      LOG_WARN("Failed to bind WHERE clause expression", "rc", strrc(rc));
      return rc;
    }
    if (bound_expressions.size() != 1) {
      LOG_WARN("WHERE clause resolved to multiple expressions", "count", bound_expressions.size());
      return RC::INTERNAL;
    }
    where_clause = std::move(bound_expressions.front());
  }

  // 步骤 5: 创建并返回UpdateStmt对象
  stmt = new (std::nothrow) UpdateStmt(table, field, new_value, std::move(where_clause));
  if (nullptr == stmt) {
    rc = RC::NOMEM;
    LOG_WARN("Failed to allocate memory for UpdateStmt");
  }

  return rc;
}