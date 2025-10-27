#include "sql/stmt/drop_index_stmt.h"
#include "common/lang/string.h"
#include "common/log/log.h"
#include "event/sql_debug.h"
#include "storage/db/db.h"
#include "storage/table/table.h"

RC DropIndexStmt::create(Db *db, const DropIndexSqlNode &drop_index, Stmt *&stmt)
{
  stmt = nullptr;

  if (db == nullptr) {
    LOG_ERROR("invalid db handle for drop index statement creation");
    return RC::INVALID_ARGUMENT;
  }

  const string &index_name  = drop_index.index_name;
  const string &table_name  = drop_index.relation_name;
  if (common::is_blank(index_name.c_str()) || common::is_blank(table_name.c_str())) {
    LOG_WARN("drop index requires non-empty table and index name");
    return RC::INVALID_ARGUMENT;
  }

  Table *table = db->find_table(table_name.c_str());
  if (table == nullptr) {
    LOG_WARN("drop index target table does not exist. table=%s", table_name.c_str());
    return RC::SCHEMA_TABLE_NOT_EXIST;
  }

  if (table->find_index(index_name.c_str()) == nullptr) {
    LOG_WARN("drop index target index does not exist. table=%s, index=%s", table_name.c_str(), index_name.c_str());
    return RC::NOTFOUND;
  }

  stmt = new DropIndexStmt(index_name, table_name);
  sql_debug("create drop index statement: index name %s, table name %s", index_name.c_str(), table_name.c_str());
  return RC::SUCCESS;
}