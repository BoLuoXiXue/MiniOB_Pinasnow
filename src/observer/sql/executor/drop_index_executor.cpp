#include "sql/executor/drop_index_executor.h"
#include "common/log/log.h"
#include "event/session_event.h"
#include "event/sql_event.h"
#include "sql/stmt/drop_index_stmt.h"
#include "session/session.h"
#include "storage/db/db.h"
#include "sql/executor/sql_result.h" // 确保包含了sql_result.h
#include "storage/table/table.h"

RC DropIndexExecutor::execute(SQLStageEvent *sql_event)
{
  RC rc = RC::SUCCESS;
  DropIndexStmt *drop_index_stmt = static_cast<DropIndexStmt *>(sql_event->stmt());
  SessionEvent *session_event = sql_event->session_event();
  Db *db = session_event->session()->get_current_db();
  SqlResult *sql_result = session_event->sql_result();

  if (nullptr == db) {
    rc = RC::SCHEMA_DB_NOT_EXIST;
    sql_result->set_state_string("no db selected");
    return rc;
  }
  Trx   *trx   = session_event->session()->current_trx();
  const string &index_name = drop_index_stmt->index_name();
  const string &table_name = drop_index_stmt->relation_name();

  Table *table = db->find_table(table_name.c_str());
  if (table == nullptr) {
    rc = RC::SCHEMA_TABLE_NOT_EXIST;
    sql_result->set_state_string("table not found");
    LOG_WARN("failed to drop index because table does not exist. table=%s", table_name.c_str());
    return rc;
  }

  rc = table->drop_index(trx, index_name.c_str());

  if (rc == RC::SUCCESS) {
    // sql_result->set_state_string("successfully drop index");
  } else {
    // sql_result->set_state_string(strrc(rc));
    LOG_WARN("failed to drop index. table=%s, index=%s, rc=%d:%s", table_name.c_str(), index_name.c_str(), rc, strrc(rc));
  }

  return rc;
}