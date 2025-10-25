#include "sql/stmt/update_stmt.h"
#include "storage/db/db.h"
#include "storage/table/table.h"
#include "storage/table/table_meta.h"
#include "storage/field/field_meta.h"
#include "common/log/log.h"
#include "common/sys/rc.h"
#include "sql/stmt/filter_stmt.h"

// 确保 AttrType 的字符串转换函数可用
const char *attr_type_to_string(AttrType type);

UpdateStmt::~UpdateStmt()
{
  if (nullptr != filter_stmt_) {
    delete filter_stmt_;
    filter_stmt_ = nullptr;
  }
}

RC UpdateStmt::create(Db *db, const UpdateSqlNode &update, Stmt *&stmt)
{
  RC rc = RC::SUCCESS;
  stmt = nullptr;

  // 步骤 1 & 2: 查找并验证表和列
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

  // 步骤 3: 类型检查与转换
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
  
  // 步骤 4: 使用 FilterStmt::create 创建 WHERE 条件
  unordered_map<string, Table *> table_map;
  table_map.insert({string(table->name()), table});

  FilterStmt *filter_stmt = nullptr;
  rc = FilterStmt::create(db, table, &table_map, update.conditions.data(), static_cast<int>(update.conditions.size()), filter_stmt);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to create filter statement for update. rc=%s", strrc(rc));
    return rc;
  }

  // 步骤 5: 创建并返回UpdateStmt对象
  stmt = new (std::nothrow) UpdateStmt(table, field, new_value, filter_stmt);
  if (nullptr == stmt) {
    rc = RC::NOMEM;
    LOG_WARN("Failed to allocate memory for UpdateStmt");
  }

  return rc;
}