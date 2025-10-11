#pragma once

#include "common/sys/rc.h"
#include "sql/stmt/stmt.h"
#include "common/lang/memory.h"
#include "sql/expr/expression.h" // <-- 引用 expression.h

class Table;
class FieldMeta;
class Value;

/**
 * @brief 更新语句
 * @ingroup Statement
 */
class UpdateStmt : public Stmt
{
public:
  // 构造函数现在接收一个表达式树
  UpdateStmt(Table *table, const FieldMeta *field, Value value, unique_ptr<Expression> where_clause)
      : table_(table),
        updated_field_(field),
        new_value_(std::move(value)),
        where_clause_(std::move(where_clause))
  {}

  ~UpdateStmt() override = default;

  StmtType type() const override { return StmtType::UPDATE; }

public:
  static RC create(Db *db, const UpdateSqlNode &update_sql, Stmt *&stmt);

public:
  Table *table() const { return table_; }
  const FieldMeta *updated_field() const { return updated_field_; }
  const Value &new_value() const { return new_value_; }
  
  // get() 返回裸指针，release() 转移所有权
  Expression *where_clause() const { return where_clause_.get(); }
  unique_ptr<Expression> release_where_clause() { return std::move(where_clause_); }

private:
  Table *table_ = nullptr;
  const FieldMeta *updated_field_ = nullptr;
  Value new_value_;
  unique_ptr<Expression> where_clause_ = nullptr; // <-- 从 ConditionFilter 替换为 Expression
};