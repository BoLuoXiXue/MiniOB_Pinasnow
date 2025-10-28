#pragma once

#include "common/lang/string.h"
#include "common/lang/vector.h"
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
      CHANGE_COLUMN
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
    
    // Setters
    void set_new_table_name(const string& name) { new_table_name_ = name; }
    void set_column_name(const string& name) { column_name_ = name; }
    void set_new_column_name(const string& name) { new_column_name_ = name; }
    void set_attr_info(unique_ptr<AttrInfoSqlNode> attr) { attr_info_ = std::move(attr); }

    // 静态工厂方法，用于从解析节点创建 Stmt 对象
    static RC create(Db *db, const AlterTableSqlNode &alter_table, Stmt *&stmt);

private:
    AlterType type_;
    string table_name_;
    string new_table_name_;
    string column_name_;
    string new_column_name_;
    unique_ptr<AttrInfoSqlNode> attr_info_;
};