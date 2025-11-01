#pragma once

#include "common/sys/rc.h"
#include "sql/stmt/stmt.h"
#include "sql/parser/parse_defs.h"
#include <vector>

class Table;
class FieldMeta;
class Value;
class FilterStmt;

/**
 * @brief 更新字段和值的配对信息
 */
struct UpdateFieldInfo
{
  const FieldMeta *field;  ///< 字段的元数据
  Value            value;  ///< 新的值
};

/**
 * @brief 更新语句
 * @ingroup Statement
 */
class UpdateStmt : public Stmt
{
public:
  // 旧构造函数：支持单字段更新（保留用于向后兼容）
  UpdateStmt(Table *table, const FieldMeta *field, Value value, FilterStmt *filter_stmt)
      : table_(table),
        filter_stmt_(filter_stmt)
  {
    UpdateFieldInfo info;
    info.field = field;
    info.value = std::move(value);
    update_fields_.push_back(std::move(info));
  }

  // 新构造函数：支持多字段更新
  UpdateStmt(Table *table, std::vector<UpdateFieldInfo> fields, FilterStmt *filter_stmt)
      : table_(table),
        update_fields_(std::move(fields)),
        filter_stmt_(filter_stmt)
  {}

  ~UpdateStmt() override;

  StmtType type() const override { return StmtType::UPDATE; }

public:
  static RC create(Db *db, const UpdateSqlNode &update_sql, Stmt *&stmt);

public:
  Table *table() const { return table_; }
  
  // 获取更新字段列表
  const std::vector<UpdateFieldInfo> &update_fields() const { return update_fields_; }
  int update_field_count() const { return static_cast<int>(update_fields_.size()); }
  
  // 为了向后兼容，提供旧接口（仅返回第一个字段）
  const FieldMeta *updated_field() const 
  { 
    return update_fields_.empty() ? nullptr : update_fields_[0].field;
  }
  const Value &new_value() const 
  { 
    static Value empty_value;
    return update_fields_.empty() ? empty_value : update_fields_[0].value;
  }
  
  // getter 返回 FilterStmt*
  FilterStmt *filter_stmt() const { return filter_stmt_; }

private:
  Table *table_ = nullptr;
  std::vector<UpdateFieldInfo> update_fields_;  ///< 更新的字段列表
  FilterStmt *filter_stmt_ = nullptr;
};