#pragma once

#include "sql/stmt/stmt.h"
#include "common/lang/memory.h"

class UnionStmt : public Stmt
{
public:
  UnionStmt() = default;
  ~UnionStmt() override = default;

  StmtType type() const override { return StmtType::UNION; }

public:
  static RC create(Db *db, UnionSqlNode &union_sql, Stmt *&stmt);

public:
  bool is_all() const { return is_all_; }
  const Stmt* left_stmt() const { return left_stmt_.get(); }
  const Stmt* right_stmt() const { return right_stmt_.get(); }

private:
  bool is_all_ = false;
  unique_ptr<Stmt> left_stmt_;
  unique_ptr<Stmt> right_stmt_;
};