#include "sql/executor/drop_table_executor.h"
#include "common/log/log.h"
#include "event/session_event.h"
#include "event/sql_event.h"
#include "sql/stmt/drop_table_stmt.h"
#include "session/session.h"
#include "storage/db/db.h"
#include "sql/executor/sql_result.h" // 确保包含了sql_result.h

RC DropTableExecutor::execute(SQLStageEvent *sql_event)
{
  RC rc = RC::SUCCESS;
  DropTableStmt *drop_table_stmt = static_cast<DropTableStmt *>(sql_event->stmt());
  SessionEvent *session_event = sql_event->session_event();
  Db *db = session_event->session()->get_current_db();
  SqlResult *sql_result = session_event->sql_result();

  if (nullptr == db) {
    rc = RC::SCHEMA_DB_NOT_EXIST;
    sql_result->set_state_string("no db selected");
    return rc;
  }
  
  const string &table_name = drop_table_stmt->table_name();

  // 调用DB的接口执行真正的删除操作
  rc = db->drop_table(table_name.c_str());
  
  if (rc == RC::SUCCESS) {
    // vvvvvvvv 这是修改过的代码行 vvvvvvvv
    // sql_result->set_state_string("seccessfully done"); // 使用 set_state_string 替代
    // ^^^^^^^^ 这是修改过的代码行 ^^^^^^^^
  } else {
    LOG_WARN("failed to drop table, rc=%d:%s", rc, strrc(rc));
    // 错误信息应该在 db->drop_table 内部设置，或在这里转换
    // 如果db->drop_table已经设置了错误信息，这里可以省略
    // sql_result->set_state_string("failed to drop table");
  }

  return rc;
}