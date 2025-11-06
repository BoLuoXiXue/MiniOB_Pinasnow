#include "sql/executor/drop_view_executor.h"
#include "common/log/log.h"
#include "event/session_event.h"
#include "event/sql_event.h"
#include "sql/stmt/drop_view_stmt.h"
#include "session/session.h"
#include "storage/db/db.h"
#include "sql/executor/sql_result.h"

RC DropViewExecutor::execute(SQLStageEvent *sql_event)
{
  RC rc = RC::SUCCESS;
  DropViewStmt *drop_view_stmt = static_cast<DropViewStmt *>(sql_event->stmt());
  SessionEvent *session_event = sql_event->session_event();
  Db *db = session_event->session()->get_current_db();
  SqlResult *sql_result = session_event->sql_result();

  if (nullptr == db) {
    rc = RC::SCHEMA_DB_NOT_EXIST;
    sql_result->set_state_string("no db selected");
    return rc;
  }
  
  const string &view_name = drop_view_stmt->view_name();

  // 调用DB的接口执行真正的删除操作
  rc = db->drop_view(view_name.c_str());
  
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to drop view, rc=%d:%s", rc, strrc(rc));
  }

  return rc;
}
