/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

//
// Created by Meiyi
//

#pragma once

#include "common/lang/string.h"
#include "common/lang/vector.h"
#include "common/lang/memory.h"
#include "common/value.h"
#include "common/lang/utility.h"
#include "common/type/lob_ref.h"

class Expression;

/**
 * @defgroup SQLParser SQL Parser
 */

/**
 * @brief 描述一个属性
 * @ingroup SQLParser
 * @details 属性，或者说字段(column, field)
 * Rel -> Relation
 * Attr -> Attribute
 */
struct RelAttrSqlNode
{
  string relation_name;   ///< relation name (may be NULL) 表名
  string attribute_name;  ///< attribute name              属性名
};

/**
 * @brief 描述比较运算符
 * @ingroup SQLParser
 */
enum CompOp
{
  EQUAL_TO,     ///< "="
  LESS_EQUAL,   ///< "<="
  NOT_EQUAL,    ///< "<>"
  LESS_THAN,    ///< "<"
  GREAT_EQUAL,  ///< ">="
  GREAT_THAN,   ///< ">"
  IS_NULL,     ///< "IS NULL"
  IS_NOT_NULL, ///< "IS NOT NULL"
  IN_OP,      ///< "IN"
  NOT_IN_OP,  ///< "NOT IN"
  EXISTS_OP,   ///< "EXISTS"，为了避免和关键字冲突，增加 op 后缀
  NOT_EXISTS_OP, ///< "NOT EXISTS"
  NO_OP
};

/**
 * @brief 条件连接类型
 */
enum class ConditionConjunction
{
  AND,  ///< AND 连接
  OR,   ///< OR 连接
  NULLCONJ, ///< 没有连接词的条件，表示解析时的第一个条件，或者单独的一个条件
};

/**
 * @brief 表示一个条件比较
 * @ingroup SQLParser
 * @details 条件比较就是SQL查询中的 where a>b 这种。
 * 一个条件比较是有两部分组成的，称为左边和右边。
 * 左边和右边理论上都可以是任意的数据，比如是字段（属性，列），也可以是数值常量。
 * 这个结构中记录的仅仅支持字段和值。
 */
struct ConditionSqlNode
{
  // 删除所有原有字段，改为使用Expression表示条件的左右两边
  unique_ptr<Expression> left_expr;   ///< 左边的表达式
  unique_ptr<Expression> right_expr;  ///< 右边的表达式
  CompOp                comp;        ///< 比较操作符
  ConditionConjunction   conjunction;  ///< 新增：与下一个条件的连接类型（AND/OR）

  // int left_is_attr;              ///< TRUE if left-hand side is an attribute
  //                                ///< 1时，操作符左边是属性名，0时，是属性值
  // Value          left_value;     ///< left-hand side value if left_is_attr = FALSE
  // RelAttrSqlNode left_attr;      ///< left-hand side attribute
  // CompOp         comp;           ///< comparison operator
  // int            right_is_attr;  ///< TRUE if right-hand side is an attribute
  //                                ///< 1时，操作符右边是属性名，0时，是属性值
  // RelAttrSqlNode right_attr;     ///< right-hand side attribute if right_is_attr = TRUE 右边的属性
  // Value          right_value;    ///< right-hand side value if right_is_attr = FALSE
};

// 新结构体，表示带别名的表，用于解析 from 子句中的表和别名，替换原 select 中 relations 类型
struct RelationWithAlias {
  string relation_name;
  string alias_name;
};

/**
 * @brief JOIN 类型枚举
 */
enum class JoinType
{
  INNER_JOIN,  // 内连接
  // 后续可以扩展 LEFT_JOIN, RIGHT_JOIN 等
};

/**
 * @brief 表示一个 JOIN 节点
 * @details 包含 JOIN 的表、类型和 ON 条件
 */
struct JoinNode
{
  JoinType                 join_type = JoinType::INNER_JOIN;   ///< JOIN 类
  RelationWithAlias        relation;    ///< 要连接的表及其别名
  vector<ConditionSqlNode> conditions;  ///< ON 条件列表（支持多个条件用 AND 或 OR 连接）
  JoinNode() = default;
};

/**
 * @brief 表示一个 ORDER BY 节点
 */
struct OrderByNode
{
  unique_ptr<Expression> expr;    ///< 排序表达式
  bool                   is_asc;  ///< 是否升序，true 为升序，false 为降序

  OrderByNode() = default;
};

/**
 * @brief 描述一个select语句
 * @ingroup SQLParser
 * @details 一个正常的select语句描述起来比这个要复杂很多，这里做了简化。
 * 一个select语句由三部分组成，分别是select, from, where。
 * select部分表示要查询的字段，from部分表示要查询的表，where部分表示查询的条件。
 * 比如 from 中可以是多个表，也可以是另一个查询语句，这里仅仅支持表，也就是 relations。
 * where 条件 conditions，这里表示使用AND串联起来多个条件。正常的SQL语句会有OR，NOT等，
 * 甚至可以包含复杂的表达式。
 */

struct SelectSqlNode
{
  vector<unique_ptr<Expression>> expressions;  ///< 查询的表达式
  vector<RelationWithAlias>                 relations;    ///< 查询的表
  vector<ConditionSqlNode>       conditions;   ///< 查询条件，使用AND串联起来多个条件
  vector<unique_ptr<Expression>> group_by;     ///< group by clause
  vector<ConditionSqlNode>                  having_conditions;  ///< HAVING 子句条件
  vector<OrderByNode>                       order_by;           ///< ORDER BY 子句
  int                                       limit_count = -1;   ///< LIMIT 子句中的行数，-1 表示未指定
};

/**
 * @brief 算术表达式计算的语法树
 * @ingroup SQLParser
 */
struct CalcSqlNode
{
  vector<unique_ptr<Expression>> expressions;  ///< calc clause
};

/**
 * @brief 描述一个insert语句
 * @ingroup SQLParser
 * @details 于Selects类似，也做了很多简化
 */
struct InsertSqlNode
{
  string         relation_name;  ///< Relation to insert into
  vector<string> field_names;    ///< 可选的字段列表，为空表示插入所有字段
  vector<Value>  values;         ///< 要插入的值
};

/**
 * @brief 描述一个delete语句
 * @ingroup SQLParser
 */
struct DeleteSqlNode
{
  string                   relation_name;  ///< Relation to delete from
  vector<ConditionSqlNode> conditions;
};

/**
 * @brief 描述一个update语句
 * @ingroup SQLParser
 */
/**
 * @brief 描述一个更新字段和值的对
 */
struct UpdateFieldValue
{
  string attribute_name;  ///< 更新的字段名
  unique_ptr<Expression>  value;           ///< 更新的值
};

struct UpdateSqlNode
{
  string                      relation_name;   ///< Relation to update
  vector<UpdateFieldValue>    update_list;     ///< 更新的字段-值列表，支持多个字段
  vector<ConditionSqlNode>    conditions;
};

/**
 * @brief 描述一个属性
 * @ingroup SQLParser
 * @details 属性，或者说字段(column, field)
 */
struct AttrInfoSqlNode
{
  AttrType type;    ///< Type of attribute
  string   name;    ///< Attribute name
  size_t   length;  ///< Length of attribute
  bool     nullable = true;///< 是否可以为空 // 暂时设置为 true
};

/**
 * @brief 描述一个create table语句
 * @ingroup SQLParser
 * @details 这里也做了很多简化。
 */
struct CreateTableSqlNode
{
  string                  relation_name;  ///< Relation name
  vector<AttrInfoSqlNode> attr_infos;     ///< attributes
  vector<string>          primary_keys;   ///< primary keys
  // TODO: integrate to CreateTableOptions
  string storage_format;  ///< storage format
  string storage_engine;  ///< storage engine
};

// Forward declaration for CreateViewSqlNode
class ParsedSqlNode;

/**
 * @brief 描述一个create view语句
 * @ingroup SQLParser
 */
struct CreateViewSqlNode
{
  string view_name;  ///< View name
  vector<string> column_names;  ///< 视图列名列表（可选）
  ParsedSqlNode *select_sql = nullptr;  ///< SELECT 语句
};

/**
 * @brief 描述一个drop table语句
 * @ingroup SQLParser
 */
struct DropTableSqlNode
{
  string relation_name;  ///< 要删除的表名
};

/**
 * @brief 描述一个drop view语句
 * @ingroup SQLParser
 */
struct DropViewSqlNode
{
  string view_name;  ///< 要删除的视图名
};

/**
 * @brief 描述一个alter table语句
 * @ingroup SQLParser
 */
struct AlterTableSqlNode
{
  enum AlterType {
    RENAME_TABLE,
    ADD_COLUMN,
    DROP_COLUMN,
    CHANGE_COLUMN,
    ADD_INDEX // 新增 Alter 类型
  };

  AlterType type;
  string relation_name;
  string new_relation_name; // for RENAME TO
  string column_name;       // for DROP COLUMN, CHANGE COLUMN (old name)
  string new_column_name;   // for CHANGE COLUMN (new name)
  unique_ptr<AttrInfoSqlNode> attr_info; // for ADD COLUMN, CHANGE COLUMN

  // --- ADD INDEX 字段 ---
  string index_name;      // for ADD INDEX
  bool is_unique = false; // for ADD INDEX
  vector<string> index_columns; // for ADD INDEX
  bool is_fulltext = false; // for ADD INDEX
  string parser_name;   // for ADD FULLTEXT INDEX
};

/**
 * @brief 描述一个analyze table语句
 * @ingroup SQLParser
 */
struct AnalyzeTableSqlNode
{
  string relation_name;  ///< 要分析的表名
};

/**
 * @brief 描述一个create index语句
 * @ingroup SQLParser
 * @details 创建索引时，需要指定索引名，表名，字段名。
 * 正常的SQL语句中，一个索引可能包含了多个字段，这里仅支持一个字段。
 */
struct CreateIndexSqlNode
{
  string        index_name;       ///< Index name
  string        relation_name;    ///< Relation name
  vector<string> attribute_names; ///< Attribute names (one or many)
  bool          is_unique = false; ///< Whether this is a unique index

  // --- FULLTEXT 字段 ---
  bool   is_fulltext = false;
  string parser_name;
};

/**
 * @brief 描述一个drop index语句
 * @ingroup SQLParser
 */
struct DropIndexSqlNode
{
  string index_name;     ///< Index name
  string relation_name;  ///< Relation name
};

/**
 * @brief 描述一个desc table语句
 * @ingroup SQLParser
 * @details desc table 是查询表结构信息的语句
 */
struct DescTableSqlNode
{
  string relation_name;
};

/**
 * @brief 描述一个load data语句
 * @ingroup SQLParser
 * @details 从文件导入数据到表中。文件中的每一行就是一条数据，每行的数据类型、字段个数都与表保持一致
 */
struct LoadDataSqlNode
{
  string relation_name;
  string file_name;
  string terminated = ",";
  string enclosed   = "\"";
};

/**
 * @brief 设置变量的值
 * @ingroup SQLParser
 * @note 当前还没有查询变量
 */
struct SetVariableSqlNode
{
  string name;
  Value  value;
};

class ParsedSqlNode;

/**
 * @brief 描述一个explain语句
 * @ingroup SQLParser
 * @details 会创建operator的语句，才能用explain输出执行计划。
 * 一个command就是一个语句，比如select语句，insert语句等。
 * 可能改成SqlCommand更合适。
 */
struct ExplainSqlNode
{
  unique_ptr<ParsedSqlNode> sql_node;
};

/**
 * @brief 描述一个UNION语句
 * @ingroup SQLParser
 */
struct UnionSqlNode
{
  bool is_all;                          ///< 是否为 UNION ALL
  unique_ptr<ParsedSqlNode> left_select;  ///< 左边的查询
  unique_ptr<ParsedSqlNode> right_select; ///< 右边的查询
};

/**
 * @brief 解析SQL语句出现了错误
 * @ingroup SQLParser
 * @details 当前解析时并没有处理错误的行号和列号
 */
struct ErrorSqlNode
{
  string error_msg;
  int    line;
  int    column;
};

/**
 * @brief 表示一个SQL语句的类型
 * @ingroup SQLParser
 */
enum SqlCommandFlag
{
  SCF_ERROR = 0,
  SCF_CALC,
  SCF_SELECT,
  SCF_UNION,
  SCF_INSERT,
  SCF_UPDATE,
  SCF_DELETE,
  SCF_CREATE_TABLE,
  SCF_CREATE_VIEW,
  SCF_DROP_TABLE,
  SCF_DROP_VIEW,
  SCF_ALTER_TABLE,
  SCF_ANALYZE_TABLE,
  SCF_CREATE_INDEX,
  SCF_DROP_INDEX,
  SCF_SYNC,
  SCF_SHOW_TABLES,
  SCF_DESC_TABLE,
  SCF_BEGIN,  ///< 事务开始语句，可以在这里扩展只读事务
  SCF_COMMIT,
  SCF_CLOG_SYNC,
  SCF_ROLLBACK,
  SCF_LOAD_DATA,
  SCF_HELP,
  SCF_EXIT,
  SCF_EXPLAIN,
  SCF_SET_VARIABLE,  ///< 设置变量
};
/**
 * @brief 表示一个SQL语句
 * @ingroup SQLParser
 */
class ParsedSqlNode
{
public:
  enum SqlCommandFlag flag;
  ErrorSqlNode        error;
  CalcSqlNode         calc;
  SelectSqlNode       selection;
  UnionSqlNode        union_; // 在 C/C++语言中，union 是一个保留关键字，因此使用 union_ 作为成员变量名
  InsertSqlNode       insertion;
  DeleteSqlNode       deletion;
  UpdateSqlNode       update;
  CreateTableSqlNode  create_table;
  CreateViewSqlNode   create_view;
  DropTableSqlNode    drop_table;
  DropViewSqlNode     drop_view;
  AlterTableSqlNode   alter_table;
  AnalyzeTableSqlNode analyze_table;
  CreateIndexSqlNode  create_index;
  DropIndexSqlNode    drop_index;
  DescTableSqlNode    desc_table;
  LoadDataSqlNode     load_data;
  ExplainSqlNode      explain;
  SetVariableSqlNode  set_variable;

public:
  ParsedSqlNode();
  explicit ParsedSqlNode(SqlCommandFlag flag);
};

/**
 * @brief 表示语法解析后的数据
 * @ingroup SQLParser
 */
class ParsedSqlResult
{
public:
  void add_sql_node(unique_ptr<ParsedSqlNode> sql_node);

  vector<unique_ptr<ParsedSqlNode>> &sql_nodes() { return sql_nodes_; }

private:
  vector<unique_ptr<ParsedSqlNode>> sql_nodes_;  ///< 这里记录SQL命令。虽然看起来支持多个，但是当前仅处理一个
};
