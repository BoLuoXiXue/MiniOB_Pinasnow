#pragma once

#include "common/sys/rc.h"
#include "sql/stmt/stmt.h"
#include "common/lang/memory.h"
#include "storage/common/condition_filter.h"

class Table;
class FieldMeta;
class Value; // 确保 Value 类有前向声明

/**
 * @brief 更新语句
 * @ingroup Statement
 */
class UpdateStmt : public Stmt
{
public:
  UpdateStmt(Table *table, const FieldMeta *field, Value value, unique_ptr<ConditionFilter> filter)
      : table_(table),
        updated_field_(field),
        new_value_(std::move(value)),
        filter_(std::move(filter))
  {}

  // 确保析构函数是虚函数，因为基类 Stmt 的析构函数是虚函数
  ~UpdateStmt() override = default;

  StmtType type() const override { return StmtType::UPDATE; }

public:
  static RC create(Db *db, const UpdateSqlNode &update_sql, Stmt *&stmt);

public:
  Table *table() const { return table_; }
  const FieldMeta *updated_field() const { return updated_field_; }
  const Value &new_value() const { return new_value_; }
  const ConditionFilter *filter() const { return filter_.get(); }

private:
  Table *table_ = nullptr;
  const FieldMeta *updated_field_ = nullptr;
  Value new_value_;
  unique_ptr<ConditionFilter> filter_ = nullptr;
};