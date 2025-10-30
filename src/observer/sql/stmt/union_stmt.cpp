#include "sql/stmt/union_stmt.h"
#include "common/log/log.h"
#include "sql/parser/parse_defs.h"

RC UnionStmt::create(Db *db, UnionSqlNode &union_sql, Stmt *&stmt)
{
  RC rc = RC::SUCCESS;
  Stmt *left_stmt = nullptr;
  Stmt *right_stmt = nullptr;

  // 递归调用 Stmt::create_stmt 来创建左子查询的 Stmt
  if (OB_FAIL(Stmt::create_stmt(db, *union_sql.left_select, left_stmt))) {
    LOG_WARN("failed to create left statement for union");
    return rc;
  }

  // 递归调用 Stmt::create_stmt 来创建右子查询的 Stmt
  if (OB_FAIL(Stmt::create_stmt(db, *union_sql.right_select, right_stmt))) {
    LOG_WARN("failed to create right statement for union");
    delete left_stmt; // 清理已成功创建的左子查询
    left_stmt = nullptr;
    return rc;
  }

  // 创建 UnionStmt 实例
  UnionStmt *union_stmt = new UnionStmt();
  union_stmt->is_all_ = union_sql.is_all;
  union_stmt->left_stmt_.reset(left_stmt);
  union_stmt->right_stmt_.reset(right_stmt);

  stmt = union_stmt;
  return rc;
}