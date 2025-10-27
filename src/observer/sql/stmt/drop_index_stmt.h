#pragma once

#include "common/lang/string.h"
#include "sql/stmt/stmt.h"

class Db;

class DropIndexStmt : public Stmt
{
public:
  DropIndexStmt(const string &index_name,const string &relation_name)
      : index_name_(index_name), relation_name_(relation_name)
  {}
  virtual ~DropIndexStmt() = default;

  StmtType type() const override { return StmtType::DROP_INDEX; }

  const string &index_name() const { return index_name_; }
  const string &relation_name() const { return relation_name_; }

  static RC create(Db *db, const DropIndexSqlNode &drop_index, Stmt *&stmt);

private:
  string index_name_;
  string relation_name_;
};