#pragma once

#include "common/lang/string.h"
#include "common/lang/vector.h"
#include "storage/index/index_meta.h" // 包含 IndexType
#include "sql/stmt/stmt.h"

class Db;

/**
 * @brief 表示修改表的语句
 * @ingroup Statement
 */
class AlterTableStmt : public Stmt
{
public:
    // 与 AlterTableSqlNode 中的枚举保持一致
    enum AlterType {
      RENAME_TABLE,
      ADD_COLUMN,
      DROP_COLUMN,
      CHANGE_COLUMN,
      ADD_INDEX
    };

    // 构造函数
    AlterTableStmt(AlterType type, const string &table_name)
      : type_(type), table_name_(table_name) {}

    // 虚析构函数
    virtual ~AlterTableStmt() = default;

    // 实现基类的纯虚函数
    StmtType type() const override { return StmtType::ALTER_TABLE; }

    // Getters
    AlterType get_alter_type() const { return type_; }
    const string &get_table_name() const { return table_name_; }
    const string &get_new_table_name() const { return new_table_name_; }
    const string &get_column_name() const { return column_name_; }
    const string &get_new_column_name() const { return new_column_name_; }
    const AttrInfoSqlNode* get_attr_info() const { return attr_info_.get(); }

    // --- ADD INDEX Getters ---
    const string& get_index_name() const { return index_name_; }
    const vector<string>& get_index_columns() const { return index_columns_; }
    bool is_unique() const { return is_unique_; }
    IndexMeta::IndexType get_index_type() const { return index_type_; }
    const string& get_parser_name() const { return parser_name_; }
    
    // Setters
    void set_new_table_name(const string& name) { new_table_name_ = name; }
    void set_column_name(const string& name) { column_name_ = name; }
    void set_new_column_name(const string& name) { new_column_name_ = name; }
    void set_attr_info(unique_ptr<AttrInfoSqlNode> attr) { attr_info_ = std::move(attr); }
    // ---  ADD INDEX Setters ---
    void set_index_info(const string& name, 
                         const vector<string>& cols, 
                         bool unique, 
                         bool is_fulltext, 
                         const string& parser);

    // 静态工厂方法，用于从解析节点创建 Stmt 对象
    static RC create(Db *db, const AlterTableSqlNode &alter_table, Stmt *&stmt);

private:
    AlterType type_;
    string table_name_;
    string new_table_name_;
    string column_name_;
    string new_column_name_;
    unique_ptr<AttrInfoSqlNode> attr_info_;

    // ---  ADD INDEX 成员 ---
    string index_name_;
    vector<string> index_columns_;
    bool is_unique_ = false;
    IndexMeta::IndexType index_type_ = IndexMeta::IndexType::BTREE;
    string parser_name_;
};