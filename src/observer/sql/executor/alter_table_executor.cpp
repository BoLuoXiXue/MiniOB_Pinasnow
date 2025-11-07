#include "sql/executor/alter_table_executor.h"
#include "common/log/log.h"
#include "event/session_event.h"
#include "event/sql_event.h"
#include "session/session.h"
#include "sql/stmt/alter_table_stmt.h"
#include "storage/db/db.h"

RC AlterTableExecutor::execute(SQLStageEvent *sql_event)
{
  Stmt    *stmt    = sql_event->stmt();
  Session *session = sql_event->session_event()->session();
  ASSERT(stmt->type() == StmtType::ALTER_TABLE,
      "alter table executor can not run this command: %d",
      static_cast<int>(stmt->type()));

  AlterTableStmt *alter_table_stmt = static_cast<AlterTableStmt *>(stmt);
  Db *db = session->get_current_db();
  if (db == nullptr) {
      // 可以在这里设置错误信息到 sql_result
      LOG_WARN("No database selected");
      return RC::SCHEMA_DB_NOT_EXIST;
  }

  RC rc = RC::SUCCESS;
  switch (alter_table_stmt->get_alter_type()) {
    case AlterTableStmt::RENAME_TABLE: {
      LOG_INFO("Executing ALTER TABLE RENAME...");
      const string& old_name = alter_table_stmt->get_table_name();
      const string& new_name = alter_table_stmt->get_new_table_name();
      rc = db->rename_table(old_name, new_name);
      break;
    }
    case AlterTableStmt::ADD_COLUMN:
    case AlterTableStmt::DROP_COLUMN:
    case AlterTableStmt::CHANGE_COLUMN: {
      LOG_INFO("Executing ALTER TABLE ADD/DROP/CHANGE COLUMN...");
      rc = db->alter_table(*alter_table_stmt);
      break;
    }
    case AlterTableStmt::ADD_INDEX: {
      LOG_INFO("Executing ALTER TABLE ADD INDEX...");
      rc = db->alter_table(*alter_table_stmt);
      break;
    }
  }

  return rc;
}