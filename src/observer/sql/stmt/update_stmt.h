#pragma once

#include "common/sys/rc.h"
#include "sql/stmt/stmt.h"
#include "sql/parser/parse_defs.h"

class Table;
class FieldMeta;
class Value;
class FilterStmt;

/**
 * @brief 更新语句
 * @ingroup Statement
 */
class UpdateStmt : public Stmt
{
public:
  // 构造函数恢复为接收 FilterStmt*
  UpdateStmt(Table *table, const FieldMeta *field, Value value, FilterStmt *filter_stmt)
      : table_(table),
        updated_field_(field),
        new_value_(std::move(value)),
        filter_stmt_(filter_stmt)
  {}

  ~UpdateStmt() override;

  StmtType type() const override { return StmtType::UPDATE; }

public:
  static RC create(Db *db, const UpdateSqlNode &update_sql, Stmt *&stmt);

public:
  Table *table() const { return table_; }
  const FieldMeta *updated_field() const { return updated_field_; }
  const Value &new_value() const { return new_value_; }
  
  // getter 恢复为返回 FilterStmt*
  FilterStmt *filter_stmt() const { return filter_stmt_; }

private:
  Table *table_ = nullptr;
  const FieldMeta *updated_field_ = nullptr;
  Value new_value_;
  FilterStmt *filter_stmt_ = nullptr;
};