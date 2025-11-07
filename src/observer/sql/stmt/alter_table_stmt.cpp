#include "sql/stmt/alter_table_stmt.h"
#include "storage/db/db.h" // 根据 create_table_stmt.h 推断需要此头文件
#include "common/log/log.h" // 几乎所有 cpp 文件都需要

void AlterTableStmt::set_index_info(const string& name, const vector<string>& cols, bool unique, bool is_fulltext, const string& parser)
{
    index_name_ = name;
    index_columns_ = cols;
    is_unique_ = unique;
    index_type_ = is_fulltext ? IndexMeta::IndexType::FULLTEXT : IndexMeta::IndexType::BTREE;
    if (is_fulltext) {
        parser_name_ = parser;
    }
}

RC AlterTableStmt::create(Db *db, const AlterTableSqlNode &alter_table, Stmt *&stmt)
{
    // db 对象在当前阶段可能未使用，但为了与 CreateTableStmt::create 保持一致，保留参数
    (void)db; 
    
    auto alter_type = static_cast<AlterTableStmt::AlterType>(alter_table.type);
    AlterTableStmt *alter_stmt = new AlterTableStmt(alter_type, alter_table.relation_name);
    
    switch(alter_type) {
        case RENAME_TABLE:
            alter_stmt->set_new_table_name(alter_table.new_relation_name);
            break;
        case ADD_COLUMN:
            // AttrInfoSqlNode的所有权从 alter_table 转移到 alter_stmt
            alter_stmt->set_attr_info(
                make_unique<AttrInfoSqlNode>(*alter_table.attr_info)
            );
            break;
        case ADD_INDEX:
            alter_stmt->set_index_info(
                alter_table.index_name,
                alter_table.index_columns,
                alter_table.is_unique,
                alter_table.is_fulltext,
                alter_table.parser_name
            );
            break;
        case DROP_COLUMN:
            alter_stmt->set_column_name(alter_table.column_name);
            break;
        case CHANGE_COLUMN:
            alter_stmt->set_column_name(alter_table.column_name);
            alter_stmt->set_new_column_name(alter_table.new_column_name);
            alter_stmt->set_attr_info(
                make_unique<AttrInfoSqlNode>(*alter_table.attr_info)
            );
            break;
    }
    
    stmt = alter_stmt;
    return RC::SUCCESS;
}