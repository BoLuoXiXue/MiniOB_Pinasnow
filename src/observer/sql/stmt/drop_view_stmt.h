#pragma once

#include "common/lang/string.h"
#include "sql/stmt/stmt.h"

class Db;

class DropViewStmt : public Stmt
{
public:
  DropViewStmt(const string &view_name)
      : view_name_(view_name)
  {}
  virtual ~DropViewStmt() = default;

  StmtType type() const override { return StmtType::DROP_VIEW; }

  const string &view_name() const { return view_name_; }

  static RC create(Db *db, const DropViewSqlNode &drop_view, Stmt *&stmt);

private:
  string view_name_;
};
