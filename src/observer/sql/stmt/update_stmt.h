#pragma once

#include "common/sys/rc.h"
#include "sql/stmt/stmt.h"
#include "sql/parser/parse_defs.h"
#include "common/lang/memory.h"
#include <vector>

class Table;
class FieldMeta;
class Value;
class FilterStmt;
class Expression;

/**
 * @brief 更新字段和值的配对信息
 */
struct UpdateFieldInfo
{
  const FieldMeta *field;           ///< 字段的元数据
  unique_ptr<Expression> value;     ///< 新的值表达式
};

/**
 * @brief 更新语句
 * @ingroup Statement
 */
class UpdateStmt : public Stmt
{
public:
  // 旧构造函数：支持单字段更新（保留用于向后兼容）
  UpdateStmt(Table *table, const FieldMeta *field, unique_ptr<Expression> value, FilterStmt *filter_stmt);

  // 新构造函数：支持多字段更新
  UpdateStmt(Table *table, std::vector<UpdateFieldInfo> fields, FilterStmt *filter_stmt);

  ~UpdateStmt() override;

  StmtType type() const override { return StmtType::UPDATE; }

public:
  static RC create(Db *db, UpdateSqlNode &update_sql, Stmt *&stmt);

public:
  Table *table() const { return table_; }
  
  // 获取更新字段列表
  std::vector<UpdateFieldInfo> &update_fields() { return update_fields_; }
  int update_field_count() const { return static_cast<int>(update_fields_.size()); }
  
  // getter 返回 FilterStmt*
  FilterStmt *filter_stmt() const { return filter_stmt_; }

private:
  Table *table_ = nullptr;
  std::vector<UpdateFieldInfo> update_fields_;  ///< 更新的字段列表
  FilterStmt *filter_stmt_ = nullptr;
};