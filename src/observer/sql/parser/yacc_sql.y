
%{

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common/log/log.h"
#include "common/lang/string.h"
#include "common/sys/rc.h"
#include "sql/parser/parse_defs.h"
#include "sql/parser/yacc_sql.hpp"
#include "sql/parser/lex_sql.h"
#include "sql/expr/expression.h"
#include "sql/expr/expr_match_against.h"
#include "sql/expr/expr_tokenize.h"

using namespace std;

string token_name(const char *sql_string, YYLTYPE *llocp)
{
  // string(const char* s, size_type n) 构造函数从指针 s 所指向的字符数组中提取 n 个字符来初始化字符串对象。
  return string(sql_string + llocp->first_column, llocp->last_column - llocp->first_column + 1);
}

int yyerror(YYLTYPE *llocp, const char *sql_string, ParsedSqlResult *sql_result, yyscan_t scanner, const char *msg)
{
  unique_ptr<ParsedSqlNode> error_sql_node = make_unique<ParsedSqlNode>(SCF_ERROR);
  error_sql_node->error.error_msg = msg;
  error_sql_node->error.line = llocp->first_line;
  error_sql_node->error.column = llocp->first_column;
  sql_result->add_sql_node(std::move(error_sql_node));
  return 0;
}

ArithmeticExpr *create_arithmetic_expression(ArithmeticExpr::Type type,
                                             Expression *left,
                                             Expression *right,
                                             const char *sql_string,
                                             YYLTYPE *llocp)
{
  ArithmeticExpr *expr = new ArithmeticExpr(type, left, right);
  expr->set_name(token_name(sql_string, llocp));
  return expr;
}

// aggregate_name 就是 ID，表示聚合函数的名称
UnboundAggregateExpr *create_aggregate_expression(const char *aggregate_name,
                                           Expression *child,
                                           const char *sql_string,
                                           YYLTYPE *llocp)
{
  UnboundAggregateExpr *expr = new UnboundAggregateExpr(aggregate_name, child);
  expr->set_name(token_name(sql_string, llocp));
  return expr;
}

FunctionExpr *create_function_expression(FunctionExpr::Type type,
                           Expression *first_argument,
                           Expression *second_argument,
                           Value *additional_arg,
                           const char *sql_string,
                           YYLTYPE *llocp)
{
  Value param;
  if (additional_arg != nullptr) {
    param = *additional_arg;
    delete additional_arg;
  }
  FunctionExpr *expr = nullptr;
  if (second_argument != nullptr) {
    expr = new FunctionExpr(type, first_argument, second_argument, param);
  } else {
    expr = new FunctionExpr(type, first_argument, param);
  }
  expr->set_name(token_name(sql_string, llocp));
  return expr;
}

%}

%define api.pure full
%define parse.error verbose
/** 启用位置标识，Bison 将自动生成 YYLTYPE 类型的定义，该类型是具有四个成员的结构体，存储 Token 位置信息，yylloc 就是该类型变量，在词法和语法分析中传递 Token 位置信息 **/
%locations
%lex-param { yyscan_t scanner }
/** 这些定义了在yyparse函数中的参数 **/
%parse-param { const char * sql_string }
%parse-param { ParsedSqlResult * sql_result }
%parse-param { void * scanner }

//标识tokens
%token  SEMICOLON
        BY
        CREATE
        DROP
        ALTER
        RENAME
        TO
        ADD
        COLUMN
        CHANGE
        GROUP
        TABLE
        TABLES
        VIEW
        INDEX
        UNIQUE
        MATCH_T
        AGAINST_T
        FULLTEXT_T
        WITH_T
        PARSER_T
        CALC
        SELECT
        UNION
        ALL
        DESC
        SHOW
        SYNC
        INSERT
        DELETE
        UPDATE
        LBRACE
        RBRACE
        COMMA
        TRX_BEGIN
        TRX_COMMIT
        TRX_ROLLBACK
        INT_T
        STRING_T
        FLOAT_T
        VECTOR_T
        DATE_T
        TEXT_T
        HELP
        EXIT
        DOT //QUOTE
        INTO
        VALUES
        FROM
        WHERE
        AND
        OR
        SET
        ON
        LOAD
        DATA
        INFILE
        EXPLAIN
        STORAGE
        FORMAT
        PRIMARY
        KEY
        ANALYZE
        FIELDS
        TERMINATED
        ENCLOSED
        EQ
        LT
        GT
        LE
        GE
        NE
        AS
        INNER
        JOIN
        LENGTH
        ROUND
        TOKENIZE_T
        DATE_FORMAT
        NULL_T
        IS
        NOT
        HAVING
        ORDER
        ASC
  LIMIT
        EXISTS
        IN
        STRING_TO_VECTOR
        VECTOR_TO_STRING
        TO_VECTOR
        FROM_VECTOR
        DISTANCE
        VECTOR_DISTANCE
        COSINE
        EUCLIDEAN
        DOT_PRODUCT

/** union 中定义各种数据类型，真实生成的代码也是union类型，所以不能有非POD类型的数据 **/
// Plain Old Data（POD），即“纯老式数据”，指的是符合C语言风格的简单数据结构类型，在内存中的布局是连续且可预测的，类似于C语言中的结构体（struct）或联合体（union），没有 C++ 引入的各种复杂特性
// Bison 将 %union 转换成名为 YYSTYPE 的 union 类型，要求其成员是 POD 类型，std::vector 或 std::string 这样的复杂对象则是使用指向指针来构造。
// 另外，YYSTYPE 宏还可以被手动定义为其他类型，比如 RMDB 中定义为自定义的 struct 类型，此时 struct 类型的成员可以包含复杂对象，仍然可以使用 %type 实现符号（语义值）与 struct 成员类型的对应关系。
%union {
  ParsedSqlNode *                            sql_node;
  ConditionSqlNode *                         condition;
  Value *                                    value;
  enum CompOp                                comp;
  RelAttrSqlNode *                           rel_attr;
  vector<AttrInfoSqlNode> *                  attr_infos;
  AttrInfoSqlNode *                          attr_info;
  Expression *                               expression;
  vector<unique_ptr<Expression>> *           expression_list;
  vector<Value> *                            value_list;
  vector<ConditionSqlNode> *                 condition_list;
  vector<RelAttrSqlNode> *                   rel_attr_list;
  vector<JoinNode> *                           relation_list;
  vector<OrderByNode> *                        order_by_list;
  vector<string> *                           key_list;
  vector<UpdateFieldValue> *                 update_list;
  char *                                     cstring;
  CreateIndexSqlNode *                       index_def_node;
  OrderByNode *                              order_by_node;
  RelationWithAlias *                       relation_with_alias;
  int                                        number;
  float                                      floats;
}
// %destructor 用于解析器错误恢复（语法错误处理）过程中需要丢弃符号时，自动释放动态分配的对应符号类型的内存。正常成功解析时，使用语义动作中自行编写的 delete 语句释放内存。
%destructor { delete $$; } <condition>
%destructor { delete $$; } <value>
%destructor { delete $$; } <rel_attr>
%destructor { delete $$; } <attr_infos>
%destructor { delete $$; } <expression>
%destructor { delete $$; } <expression_list>
%destructor { delete $$; } <value_list>
%destructor { delete $$; } <condition_list>
// %destructor { delete $$; } <rel_attr_list>
%destructor { delete $$; } <relation_list>
%destructor { delete $$; } <order_by_list>
// 不需要 cstring 的 %destructor ，因为 cstring 是直接指向 lexer 分配的 char*，在 sql_parse 函数中统一释放
%destructor { delete $$; } <order_by_node>
%destructor { delete $$; } <relation_with_alias>
%destructor { delete $$; } <key_list>
%destructor { delete $$; } <update_list>

%token <number> NUMBER
%token <floats> FLOAT
%token <cstring> ID
%token <cstring> SSS

//非终结符
/** type 定义了各种解析后的结果输出的是什么类型。类型对应了 union 中的定义的成员变量名称 **/
%type <number>              type
%type <condition>           condition
%type <value>               value
%type <value>               unsigned_value 
%type <number>              number
// null 新增: opt_null_def
%type <number>              opt_null_def
%type <cstring>             identifier
%type <cstring>             relation
// alias、join-tables 新增: join_list、 relation_with_alias
%type <relation_list>       join_list
// order by 新增: order_by、 order_by_list, order_by_item、 opt_order_direction
%type <order_by_list>       order_by
%type <order_by_list>       order_by_list
%type <order_by_node>       order_by_item
%type <number>              opt_order_direction
%type <number>              limit
%type <relation_with_alias> relation_with_alias
%type <comp>                comp_op
%type <rel_attr>            rel_attr
%type <attr_infos>          attr_def_list
%type <attr_info>           attr_def
%type <value_list>          value_list
%type <condition_list>      where
%type <condition_list>      condition_list
%type <cstring>             storage_format
%type <key_list>            primary_key
%type <key_list>            attr_list
%type <relation_list>       rel_list
%type <expression>          expression
%type <expression>          aggregate_expression
// function 新增: function_expression
%type <expression>          function_expression
// alias 新增： expression_with_alias
%type <expression>          expression_with_alias
%type <expression_list>     expression_list
%type <expression_list>     group_by
// having 新增: having
%type <condition_list>      having
%type <cstring>             fields_terminated_by
%type <cstring>             enclosed_by
%type <update_list>         update_set_list
%type <sql_node>            calc_stmt
%type <sql_node>            select_stmt
%type <sql_node>            insert_stmt
%type <sql_node>            update_stmt
%type <sql_node>            delete_stmt
%type <sql_node>            create_table_stmt
%type <sql_node>            create_view_stmt
%type <sql_node>            drop_table_stmt
%type <sql_node>            alter_table_stmt
%type <sql_node>            drop_view_stmt
%type <sql_node>            analyze_table_stmt
%type <sql_node>            show_tables_stmt
%type <sql_node>            desc_table_stmt
%type <sql_node>            create_index_stmt
%type <sql_node>            drop_index_stmt
%type <sql_node>            sync_stmt
%type <sql_node>            begin_stmt
%type <sql_node>            commit_stmt
%type <sql_node>            rollback_stmt
%type <sql_node>            load_data_stmt
%type <sql_node>            explain_stmt
%type <sql_node>            set_variable_stmt
%type <sql_node>            help_stmt
%type <index_def_node>      opt_unique_or_fulltext // 替换 opt_unique 和 opt_fulltext_parser
%type <cstring>             opt_parser
%type <index_def_node>      index_def
%type <index_def_node>      alter_index_def
%type <sql_node>            exit_stmt
%type <sql_node>            single_select_stmt
%type <sql_node>            command_wrapper
// commands should be a list but I use a single command instead
%type <sql_node>            commands

// 运算符优先级和结合性声明
%left '+' '-'
%left '*' '/'
// 由于 '-' 既可以作为二元运算符（减法），也可以作为一元运算符（负号），所以这里先创建一个“伪符号（Pseudo-Token）”以便于后续指定一元负号的优先级
%right UMINUS
%%

commands: command_wrapper opt_semicolon  //commands or sqls. parser starts here.
  {
    unique_ptr<ParsedSqlNode> sql_node = unique_ptr<ParsedSqlNode>($1);
    sql_result->add_sql_node(std::move(sql_node));
  }
  ;

command_wrapper:
    calc_stmt
  | select_stmt
  | insert_stmt
  | update_stmt
  | delete_stmt
  | create_table_stmt
  | create_view_stmt
  | drop_table_stmt
  | drop_view_stmt
  | alter_table_stmt
  | analyze_table_stmt
  | show_tables_stmt
  | desc_table_stmt
  | create_index_stmt
  | drop_index_stmt
  | sync_stmt
  | begin_stmt
  | commit_stmt
  | rollback_stmt
  | load_data_stmt
  | explain_stmt
  | set_variable_stmt
  | help_stmt
  | exit_stmt
    ;


// 新增：通用标识符规则，包含所有可能作为标识符的关键字
// 注意需要将规则放置在 commands 后面，因为 commands 是整个语法规则定义的入口
identifier:
    ID { $$ = $1; }
    | DATA { 
      $$ = strdup("data"); 
      // 对于关键字转换的字符串，也需要使用 strdup 并加入 yyextra 向量中，确保在 sql_parse 函数结束时统一释放
      // 通过 scanner 来访问 yyextra
      static_cast<std::vector<char*>*>(yyget_extra(scanner))->push_back($$); 
    }
    // 如果将来有其他关键字也需要作为标识符，在这里添加
    // | FORMAT { $$ = strdup("format"); static_cast<std::vector<char*>*>(yyget_extra(scanner))->push_back($$); }
    ;

exit_stmt:      
    EXIT {
      (void)yynerrs;  // 这么写为了消除yynerrs未使用的告警。如果你有更好的方法欢迎提PR
      $$ = new ParsedSqlNode(SCF_EXIT);
    };

help_stmt:
    HELP {
      $$ = new ParsedSqlNode(SCF_HELP);
    };

sync_stmt:
    SYNC {
      $$ = new ParsedSqlNode(SCF_SYNC);
    }
    ;

begin_stmt:
    TRX_BEGIN  {
      $$ = new ParsedSqlNode(SCF_BEGIN);
    }
    ;

commit_stmt:
    TRX_COMMIT {
      $$ = new ParsedSqlNode(SCF_COMMIT);
    }
    ;

rollback_stmt:
    TRX_ROLLBACK  {
      $$ = new ParsedSqlNode(SCF_ROLLBACK);
    }
    ;

drop_table_stmt:    /*drop table 语句的语法解析树*/
    DROP TABLE identifier {
      $$ = new ParsedSqlNode(SCF_DROP_TABLE);
      $$->drop_table.relation_name = $3;
    };

drop_view_stmt:    /*drop view 语句的语法解析树*/
    DROP VIEW identifier {
      $$ = new ParsedSqlNode(SCF_DROP_VIEW);
      $$->drop_view.view_name = $3;
    };

alter_table_stmt:
    ALTER TABLE ID RENAME TO ID
    {
        $$ = new ParsedSqlNode(SCF_ALTER_TABLE);
        auto &alter_table = $$->alter_table;
        alter_table.type = AlterTableSqlNode::RENAME_TABLE;
        alter_table.relation_name = $3;
        alter_table.new_relation_name = $6;
    }
    | ALTER TABLE ID ADD COLUMN attr_def
    {
        $$ = new ParsedSqlNode(SCF_ALTER_TABLE);
        auto &alter_table = $$->alter_table;
        alter_table.type = AlterTableSqlNode::ADD_COLUMN;
        alter_table.relation_name = $3;
        alter_table.attr_info = unique_ptr<AttrInfoSqlNode>($6);
    }
    | ALTER TABLE ID DROP COLUMN ID
    {
        $$ = new ParsedSqlNode(SCF_ALTER_TABLE);
        auto &alter_table = $$->alter_table;
        alter_table.type = AlterTableSqlNode::DROP_COLUMN;
        alter_table.relation_name = $3;
        alter_table.column_name = $6;
    }
    | ALTER TABLE ID CHANGE COLUMN ID attr_def
    {
        $$ = new ParsedSqlNode(SCF_ALTER_TABLE);
        auto &alter_table = $$->alter_table;
        alter_table.type = AlterTableSqlNode::CHANGE_COLUMN;
        alter_table.relation_name = $3;
        alter_table.column_name = $6;
        alter_table.new_column_name = $7->name;
        alter_table.attr_info = unique_ptr<AttrInfoSqlNode>($7);
    }
    | ALTER TABLE ID ADD alter_index_def // 使用新的 alter_index_def 规则
    {
        $$ = new ParsedSqlNode(SCF_ALTER_TABLE);
       auto &alter_table = $$->alter_table;
        alter_table.type = AlterTableSqlNode::ADD_INDEX;
        alter_table.relation_name = $3;
        // $5 是一个 CreateIndexSqlNode 指针
        alter_table.index_name = $5->index_name;
        alter_table.is_unique = $5->is_unique;
        alter_table.index_columns.swap($5->attribute_names);
        alter_table.is_fulltext = $5->is_fulltext;
        alter_table.parser_name = $5->parser_name;
        delete $5; // 释放临时的 CreateIndexSqlNode
    }
    ;

analyze_table_stmt:  /* analyze table 语法的语法解析树*/
    ANALYZE TABLE identifier {
      $$ = new ParsedSqlNode(SCF_ANALYZE_TABLE);
      $$->analyze_table.relation_name = $3;
    }
    ;

show_tables_stmt:
    SHOW TABLES {
      $$ = new ParsedSqlNode(SCF_SHOW_TABLES);
    }
    ;

desc_table_stmt:
    DESC identifier  {
      $$ = new ParsedSqlNode(SCF_DESC_TABLE);
      $$->desc_table.relation_name = $2;
    }
    ;

// --- opt_parser 规则 ---
opt_parser:
    /* empty */ { $$ = nullptr; }
    | WITH_T PARSER_T ID { $$ = $3; }
    ; 

// 新规则：处理 INDEX 之前的关键字 (UNIQUE 或 FULLTEXT)
opt_unique_or_fulltext:
    /* empty */ 
    {
        $$ = new CreateIndexSqlNode;
        $$->is_unique = false;
        $$->is_fulltext = false;
    }
    | UNIQUE
    {
        $$ = new CreateIndexSqlNode;
        $$->is_unique = true;
        $$->is_fulltext = false;
    }
    | FULLTEXT_T
    {
        $$ = new CreateIndexSqlNode;
        $$->is_unique = false;
        $$->is_fulltext = true;
    }
    ;

index_def:
    opt_unique_or_fulltext INDEX ID ON ID LBRACE attr_list RBRACE opt_parser
    {
      $$ = $1; // $1 已经是包含 unique/fulltext 信息的 CreateIndexSqlNode*
      $$->index_name = $3;
      $$->relation_name = $5;
      $$->attribute_names.swap(*$7);
      delete $7;

      if ($1->is_fulltext && $9 != nullptr) {
          $$->parser_name = $9;
          // free($9);
      } else if ($1->is_fulltext) {
          // 如果是 FULLTEXT 但 $9 == nullptr (没有 WITH PARSER)，则设置默认值
          // (或者在 create_index_stmt.cpp 中检查)
          $$->parser_name = "jieba"; // 假设 jieba 是默认值
      }
    }
    ;

// 专用于 ALTER TABLE 的索引定义规则 (不含 ON ID)
alter_index_def:
    opt_unique_or_fulltext INDEX ID LBRACE attr_list RBRACE opt_parser
    {
      $$ = $1; // $1 包含 unique/fulltext 信息
      $$->index_name = $3;
      // 注意：relation_name 在这里是缺失的，
      // 但这没问题，因为 alter_table_stmt 规则  会从 $3 (ALTER TABLE ID) 处获取
      $$->attribute_names.swap(*$5);
      delete $5;

      // --- 在这里处理 parser ---
      if ($1->is_fulltext && $7 != nullptr) {
        $$->parser_name = $7;
        // free($7);
      } else if ($1->is_fulltext) {
        $$->parser_name = "jieba"; // 假设 jieba 是默认值
      }
    }
    ;

create_index_stmt:    /*create index 语句的语法解析树*/
    // CREATE INDEX ID ON ID LBRACE attr_list RBRACE
    CREATE index_def
    {
      $$ = new ParsedSqlNode(SCF_CREATE_INDEX);
      CreateIndexSqlNode &create_index = $$->create_index;
      // $2 是 index_def 规则 [cite: 357-362] 返回的 CreateIndexSqlNode*
      // 不能使用 memcpy ，因为它包含 std::vector 和 std::string (非 POD 类型)
      create_index.index_name = std::move($2->index_name);
      create_index.relation_name = std::move($2->relation_name);
      create_index.attribute_names = std::move($2->attribute_names);
      create_index.is_unique = $2->is_unique;
      create_index.is_fulltext = $2->is_fulltext;
      create_index.parser_name = std::move($2->parser_name);
     
      delete $2; // 现在可以安全删除 $2 的外壳
    }
    ;

drop_index_stmt:      /*drop index 语句的语法解析树*/
    DROP INDEX identifier ON identifier
    {

      $$ = new ParsedSqlNode(SCF_DROP_INDEX);
      $$->drop_index.index_name = $3;
      $$->drop_index.relation_name = $5;
    }
    ;
create_table_stmt:    /*create table 语句的语法解析树*/
    CREATE TABLE identifier LBRACE attr_def_list primary_key RBRACE storage_format
    {
      $$ = new ParsedSqlNode(SCF_CREATE_TABLE);
      CreateTableSqlNode &create_table = $$->create_table;
      create_table.relation_name = $3;
      //free($3);

      create_table.attr_infos.swap(*$5);
      delete $5;

      if ($6 != nullptr) {
        create_table.primary_keys.swap(*$6);
        delete $6;
      }
      if ($8 != nullptr) {
        create_table.storage_format = $8;
      }
    }
    ;

create_view_stmt:    /*create view 语句的语法解析树*/
    CREATE VIEW identifier AS single_select_stmt
    {
      $$ = new ParsedSqlNode(SCF_CREATE_VIEW);
      $$->create_view.view_name = $3;
      $$->create_view.select_sql = $5;
      // 列名列表为空
    }
    | CREATE VIEW identifier LBRACE attr_list RBRACE AS single_select_stmt
    {
      $$ = new ParsedSqlNode(SCF_CREATE_VIEW);
      $$->create_view.view_name = $3;
      $$->create_view.column_names.swap(*$5);
      $$->create_view.select_sql = $8;
      delete $5;
    }
    ;
    
attr_def_list:
    attr_def
    {
      $$ = new vector<AttrInfoSqlNode>;
      $$->emplace_back(*$1);
      delete $1;
    }
    | attr_def_list COMMA attr_def
    {
      $$ = $1;
      $$->emplace_back(*$3);
      delete $3;
    }
    ;

// 新增: opt_null_def 规则
opt_null_def:
    /* empty */
    {
      $$ = 1; // 默认为 1，和 mysql 适配
    }
    | NULL_T
    {
      $$ = 1; // 显式声明 NULL，$$ = 1 (true)
    }
    | NOT NULL_T
    {
      $$ = 0; // 声明 NOT NULL，$$ = 0 (false)
    }
    ;
    
attr_def:
    identifier type LBRACE number RBRACE opt_null_def
    {
      $$ = new AttrInfoSqlNode;
      $$->type = (AttrType)$2;
      $$->name = $1;
      $$->length = $4;
      $$->nullable = $6;
    }
    | identifier type opt_null_def
    {
      $$ = new AttrInfoSqlNode;
      $$->type = (AttrType)$2;
      $$->name = $1;
      if ($$->type == AttrType::TEXTS) {
        $$->length = LOB_REF_SIZE;
      } else if ($$->type == AttrType::VECTORS) {
        $$->length = 2048;  // Default vector dimension
      } else {
        $$->length = 4;
      }
      $$->nullable = $3;
    }
    ;
number:
    NUMBER {$$ = $1;}
    ;
type:
    INT_T      { $$ = static_cast<int>(AttrType::INTS); }
    | STRING_T { $$ = static_cast<int>(AttrType::CHARS); }
    | FLOAT_T  { $$ = static_cast<int>(AttrType::FLOATS); }
    | VECTOR_T { $$ = static_cast<int>(AttrType::VECTORS); }
    | DATE_T   { $$ = static_cast<int>(AttrType::DATES); }
  | TEXT_T   { $$ = static_cast<int>(AttrType::TEXTS); }
    ;
primary_key:
    /* empty */
    {
      $$ = nullptr;
    }
    | COMMA PRIMARY KEY LBRACE attr_list RBRACE
    {
      $$ = $5;
    }
    ;

attr_list:
    identifier {
      $$ = new vector<string>();
      $$->push_back($1);
    }
    | identifier COMMA attr_list {
      if ($3 != nullptr) {
        $$ = $3;
      } else {
        $$ = new vector<string>;
      }

      $$->insert($$->begin(), $1);
    }
    ;

insert_stmt:        /*insert   语句的语法解析树*/
    INSERT INTO identifier VALUES LBRACE value_list RBRACE 
    {
      $$ = new ParsedSqlNode(SCF_INSERT);
      $$->insertion.relation_name = $3;
      $$->insertion.values.swap(*$6);
      delete $6;
    }
    | INSERT INTO identifier LBRACE attr_list RBRACE VALUES LBRACE value_list RBRACE
    {
      $$ = new ParsedSqlNode(SCF_INSERT);
      $$->insertion.relation_name = $3;
      if ($5 != nullptr) {
        $$->insertion.field_names.swap(*$5);
        delete $5;
      }
      $$->insertion.values.swap(*$9);
      delete $9;
    }
    ;

value_list:
    value
    {
      $$ = new vector<Value>;
      $$->emplace_back(*$1);
      delete $1;
    }
    // 注意这里使用的是左递归，所以用 emplace_back
    | value_list COMMA value { 
      $$ = $1;
      $$->emplace_back(*$3);
      delete $3;
    }
    ;
// @ 符号是用于位置跟踪 (Location Tracking) 的操作符，在语法规则中访问右侧符号和设置左侧符号的位置信息，和访问语义值类似，@$ 表示左侧符号的位置信息，即该符号的 yylloc，@n 等表示右侧对应位置的符号的位置信息。
value:
    NUMBER {
      $$ = new Value((int)$1);
      @$ = @1;
    }
    |FLOAT {
      $$ = new Value((float)$1);
      @$ = @1;
    }
    // 新增处理负数的情况，这个规则和 expression 中的一元负号规则冲突，但不影响使用
    | '-' NUMBER {
      $$ = new Value(-(int)$2);
      @$ = @$; // @$ 自动覆盖整个规则范围，自动合并 @1（负号）和 @2（数字）的位置信息
    }
    | '-' FLOAT {
      $$ = new Value(-(float)$2);
      @$ = @$;
    }
    |SSS {
      // common::substr 分配内存提取下标1到length-2的子串，去掉引号
      char *tmp = common::substr($1,1,strlen($1)-2);
      $$ = new Value(tmp);
      free(tmp);
    }
    | NULL_T {
      $$ = new Value();
      $$->set_null();
      @$ = @1;
    }
    | function_expression {
      Value literal_value;
      RC rc = $1->try_get_value(literal_value);
      if (rc != RC::SUCCESS) {
        LOG_WARN("failed to evaluate function expression as literal. rc=%s", strrc(rc));
        literal_value.set_null();
      }
      $$ = new Value(literal_value);
      delete $1;
      @$ = @1;
    }
    ;

// 仅包含无符号字面量，供 expression 使用，避免和 value 中的负数规则冲突
unsigned_value:
    NUMBER {
      $$ = new Value((int)$1);
      @$ = @1;
    }
  | FLOAT {
      $$ = new Value((float)$1);
      @$ = @1;
    }
  | SSS {
      char *tmp = common::substr($1,1,strlen($1)-2);
      $$ = new Value(tmp);
      free(tmp);
    }
  | NULL_T {
      $$ = new Value();
      $$->set_null();
      @$ = @1;
    }
  ;

storage_format:
    /* empty */
    {
      $$ = nullptr;
    }
    | STORAGE FORMAT EQ identifier
    {
      $$ = $4;
    }
    ;
    
delete_stmt:    /*  delete 语句的语法解析树*/
    DELETE FROM identifier where 
    {
      $$ = new ParsedSqlNode(SCF_DELETE);
      $$->deletion.relation_name = $3;
      if ($4 != nullptr) {
        $$->deletion.conditions.swap(*$4);
        delete $4;
      }
    }
    ;
update_stmt:      /*  update 语句的语法解析树*/
    UPDATE identifier SET update_set_list where 
    {
      $$ = new ParsedSqlNode(SCF_UPDATE);
      $$->update.relation_name = $2;
      if ($4 != nullptr) {
        $$->update.update_list.swap(*$4);
        delete $4;
      }
      if ($5 != nullptr) {
        $$->update.conditions.swap(*$5);
        delete $5;
      }
    }
    ;
update_set_list:
    identifier EQ expression
    {
      $$ = new vector<UpdateFieldValue>;
      UpdateFieldValue field_value;
      field_value.attribute_name = $1;
      field_value.value = unique_ptr<Expression>($3);
      $$->emplace_back(std::move(field_value));
    }
    | update_set_list COMMA identifier EQ expression
    {
      $$ = $1;
      UpdateFieldValue field_value;
      field_value.attribute_name = $3;
      field_value.value = unique_ptr<Expression>($5);
      $$->emplace_back(std::move(field_value));
    }
    ;
select_stmt:        /* select 语句的语法解析树, 支持 UNION */
    single_select_stmt
    {
      $$ = $1;
    }
    | select_stmt UNION ALL single_select_stmt
    {
      $$ = new ParsedSqlNode(SCF_UNION);
      $$->union_.is_all = true;
      $$->union_.left_select = unique_ptr<ParsedSqlNode>($1);
      $$->union_.right_select = unique_ptr<ParsedSqlNode>($4);
    }
    | select_stmt UNION single_select_stmt
    {
      $$ = new ParsedSqlNode(SCF_UNION);
      $$->union_.is_all = false;
      $$->union_.left_select = unique_ptr<ParsedSqlNode>($1);
      $$->union_.right_select = unique_ptr<ParsedSqlNode>($3);
    }
    ;

single_select_stmt:        /* 当 select 语句不包含union时，执行原始的select语句（也就是单个查询） */
    SELECT expression_list FROM rel_list where group_by having order_by limit
    {
      $$ = new ParsedSqlNode(SCF_SELECT); 
      if ($2 != nullptr) {
        $$->selection.expressions.swap(*$2);
        delete $2;
      }

      // $4 若有连接条件，则需要和 $5 一起传入 selection.conditions 中
      if ($4 != nullptr) {
        for (JoinNode &join_node : *$4) {
          $$->selection.relations.push_back(join_node.relation);
          // 将连接条件添加到 conditions 中（需要移动）
          if (!join_node.conditions.empty()) {
            $$->selection.conditions.insert($$->selection.conditions.end(), 
                std::make_move_iterator(join_node.conditions.begin()), 
                std::make_move_iterator(join_node.conditions.end()));
          }
        }
        // $$->selection.relations.swap(*$4);
        delete $4;
      }

      if ($5 != nullptr) {
        // 将 where 条件添加到 conditions 中，因为 selection.conditions 已经包含了连接条件，不能直接 swap
        // $$->selection.conditions.swap(*$5);
        $$->selection.conditions.insert($$->selection.conditions.end(),
        std::make_move_iterator($5->begin()),
        std::make_move_iterator($5->end()));
        delete $5;
      }

      if ($6 != nullptr) {
        $$->selection.group_by.swap(*$6);
        delete $6;
      }

      // 处理 HAVING 子句
      if ($7 != nullptr) {
        $$->selection.having_conditions.swap(*$7);
        delete $7;
      }

      // 处理 ORDER BY 子句
      if ($8 != nullptr) {
        $$->selection.order_by.swap(*$8);
        delete $8;
      }

      $$->selection.limit_count = $9;
    }
    // 无表查询语句，比如 SELECT 1+1 等
    | SELECT expression_list limit
    {
      $$ = new ParsedSqlNode(SCF_SELECT);
      if ($2 != nullptr) {
        $$->selection.expressions.swap(*$2);
        delete $2;
      }
      $$->selection.limit_count = $3;
    }
    ;

calc_stmt:
    CALC expression_list
    {
      $$ = new ParsedSqlNode(SCF_CALC);
      $$->calc.expressions.swap(*$2);
      delete $2;
    }
    ;

// 带别名的表达式
expression_with_alias:
    expression
    {
      $$ = $1;
    }
    | expression AS identifier
    {
      $1->set_alias($3);
      $$ = $1;
    }
    | expression identifier
    {
      $1->set_alias($2);
      $$ = $1;
    }
    ;

expression_list:
    expression_with_alias
    {
      $$ = new vector<unique_ptr<Expression>>;
      $$->emplace_back($1);
    }
    // 注意这里的语法规则是右递归解析 expression_list，所以要把新的 expression 插入到 vector 的开头（也就是下面的 emplace 函数）
    | expression_with_alias COMMA expression_list
    {
      if ($3 != nullptr) {
        $$ = $3;
      } else {
        $$ = new vector<unique_ptr<Expression>>;
      }
      $$->emplace($$->begin(), $1);
    }
    ;
    // 认为 is/is not null 不会出现在字段中，而只会出现在条件表达式中，所以放在 condition 中处理，而不是 expression 中
expression:
    expression '+' expression {
      $$ = create_arithmetic_expression(ArithmeticExpr::Type::ADD, $1, $3, sql_string, &@$);
    }
    | expression '-' expression {
      $$ = create_arithmetic_expression(ArithmeticExpr::Type::SUB, $1, $3, sql_string, &@$);
    }
    | expression '*' expression {
      $$ = create_arithmetic_expression(ArithmeticExpr::Type::MUL, $1, $3, sql_string, &@$);
    }
    | expression '/' expression {
      $$ = create_arithmetic_expression(ArithmeticExpr::Type::DIV, $1, $3, sql_string, &@$);
    }
    // 新增子查询表达式的支持
    | LBRACE select_stmt RBRACE {
      // 子查询表达式（用于WHERE， 如 col = (select ...)）
      // 传入 ParsedSqlNode 指针，表示子查询
      $$ = new UnboundSubQueryExpr($2);
      $$->set_name(token_name(sql_string, &@$));
    }
    | LBRACE expression RBRACE {
      $$ = $2;
      $$->set_name(token_name(sql_string, &@$));
    }
    // %prec（Precedence）指定此处 '-' 的优先级为 UMINUS，覆盖原有优先级
    // 因为这条规则比 expression: value 规则定义更靠前，所以一元负号的情况只会匹配到 '-' expression，不会匹配到 value
    | '-' expression %prec UMINUS {
      $$ = create_arithmetic_expression(ArithmeticExpr::Type::NEGATIVE, $2, nullptr, sql_string, &@$);
    }
    | '*' {
      $$ = new StarExpr();
    }
    | identifier DOT '*' {
      $$ = new StarExpr($1);
    }
    // 改为只接受“无符号字面量”，避免与一元负号产生二义性
    | unsigned_value {
      $$ = new ValueExpr(*$1);
      $$->set_name(token_name(sql_string, &@$));
      delete $1;
    }
    | rel_attr {
      RelAttrSqlNode *node = $1;
      $$ = new UnboundFieldExpr(node->relation_name, node->attribute_name);
      $$->set_name(token_name(sql_string, &@$));
      delete $1;
    }
    | function_expression {
      $$ = $1;
    }
    | aggregate_expression {
      $$ = $1;
    }
    | MATCH_T LBRACE expression RBRACE AGAINST_T LBRACE expression RBRACE
    {
      // 直接创建一个 ExprMatchAgainst 表达式对象 
      $$ = new ExprMatchAgainst(unique_ptr<Expression>($3), unique_ptr<Expression>($7));
      // 像其他表达式规则一样，设置位置信息
      $$->set_name(token_name(sql_string, &@$));
    }
    ;

aggregate_expression:
    identifier LBRACE expression RBRACE {
      $$ = create_aggregate_expression($1, $3, sql_string, &@$);
    }
    ;

function_expression:
    // 基础函数
    LENGTH LBRACE expression RBRACE {
      $$ = create_function_expression(FunctionExpr::Type::LENGTH, $3, nullptr, nullptr, sql_string, &@$);
    }
    | ROUND LBRACE expression RBRACE {
      $$ = create_function_expression(FunctionExpr::Type::ROUND, $3, nullptr, nullptr, sql_string, &@$);
    }
    | ROUND LBRACE expression COMMA value RBRACE {
      $$ = create_function_expression(FunctionExpr::Type::ROUND, $3, nullptr, $5, sql_string, &@$);
    }
    | DATE_FORMAT LBRACE expression COMMA value RBRACE {
      $$ = create_function_expression(FunctionExpr::Type::DATE_FORMAT, $3, nullptr, $5, sql_string, &@$);
    }
    // 向量函数
    | STRING_TO_VECTOR LBRACE expression RBRACE {
      $$ = create_function_expression(FunctionExpr::Type::STRING_TO_VECTOR, $3, nullptr, nullptr, sql_string, &@$);
    }
    | TO_VECTOR LBRACE expression RBRACE {
      $$ = create_function_expression(FunctionExpr::Type::STRING_TO_VECTOR, $3, nullptr, nullptr, sql_string, &@$);
    }
    | VECTOR_TO_STRING LBRACE expression RBRACE {
      $$ = create_function_expression(FunctionExpr::Type::VECTOR_TO_STRING, $3, nullptr, nullptr, sql_string, &@$);
    }
    | FROM_VECTOR LBRACE expression RBRACE {
      $$ = create_function_expression(FunctionExpr::Type::VECTOR_TO_STRING, $3, nullptr, nullptr, sql_string, &@$);
    }
    | DISTANCE LBRACE expression COMMA expression COMMA value RBRACE {
      $$ = create_function_expression(FunctionExpr::Type::DISTANCE, $3, $5, $7, sql_string, &@$);
    }
    | VECTOR_DISTANCE LBRACE expression COMMA expression COMMA value RBRACE {
      $$ = create_function_expression(FunctionExpr::Type::DISTANCE, $3, $5, $7, sql_string, &@$);
    }
    | COSINE LBRACE expression COMMA expression RBRACE {
      $$ = create_function_expression(FunctionExpr::Type::COSINE_DISTANCE, $3, $5, nullptr, sql_string, &@$);
    }
    | EUCLIDEAN LBRACE expression COMMA expression RBRACE {
      $$ = create_function_expression(FunctionExpr::Type::EUCLIDEAN_DISTANCE, $3, $5, nullptr, sql_string, &@$);
    }
    | DOT_PRODUCT LBRACE expression COMMA expression RBRACE {
      $$ = create_function_expression(FunctionExpr::Type::DOT_PRODUCT, $3, $5, nullptr, sql_string, &@$);
    }
    | TOKENIZE_T LBRACE expression COMMA expression RBRACE {
      $$ = new ExprTokenize(unique_ptr<Expression>($3), unique_ptr<Expression>($5));
      $$->set_name(token_name(sql_string, &@$));
    }
    ;

rel_attr:
    identifier {
      $$ = new RelAttrSqlNode;
      $$->attribute_name = $1;
    }
    | identifier DOT identifier {
      $$ = new RelAttrSqlNode;
      $$->relation_name  = $1;
      $$->attribute_name = $3;
    }
    ;

relation:
    identifier {
      $$ = $1;
    }
    ;
// 带别名的表引用
relation_with_alias:
    relation {
      $$ = new RelationWithAlias;
      $$->relation_name = $1;
      // alias_name 为空表示没有别名
    }
    | relation AS identifier
    {
      $$ = new RelationWithAlias;
      $$->relation_name = $1;
      $$->alias_name = $3;
    }
    | relation identifier
    {
      $$ = new RelationWithAlias;
      $$->relation_name = $1;
      $$->alias_name = $2;
    }
    ;

// 表示只用 INNER JOIN 连接的多个表
join_list:
    relation_with_alias {
      $$ = new vector<JoinNode>();
      JoinNode node;
      node.relation = *$1;
      $$->emplace_back(std::move(node));
      delete $1;
    }
    | join_list INNER JOIN relation_with_alias {
      // 递归：添加新的连接到列表
      $$ = $1;
      JoinNode node;
      node.relation = *$4;
      $$->emplace_back(std::move(node));
      delete $4;
    }
    | join_list INNER JOIN relation_with_alias ON condition_list {
      // 带条件的递归
      $$ = $1;
      JoinNode node;
      node.relation = *$4;
      if ($6 != nullptr) {
        node.conditions.swap(*$6);
        delete $6;
      }
      $$->emplace_back(std::move(node));
      delete $4;
    }
    ;

rel_list:
    join_list {
      $$ = $1;
    }
    | join_list COMMA rel_list {
      // 处理逗号连接多个 join_list
      if ($3 != nullptr) {
        $$ = $3;
      } else {
        $$ = new vector<JoinNode>();
      }
      
      // 将 $1 的所有 JoinNode 插入到 $$ 的开头
      $$->insert($$->begin(), 
                 std::make_move_iterator($1->begin()),
                 std::make_move_iterator($1->end()));
      delete $1;
    }
    ;

where:
    /* empty */
    {
      $$ = nullptr;
    }
    | WHERE condition_list {
      $$ = $2;  
    }
    ;
condition_list:
    /* empty */
    {
      $$ = nullptr;
    }
    | condition {
      $$ = new vector<ConditionSqlNode>;
      // 单个条件，或者第一个条件，标记为 NULLCONJ
      $1->conjunction = ConditionConjunction::NULLCONJ;
      // 含 unique_ptr 成员变量的对象不能拷贝只能移动
      $$->emplace_back(std::move(*$1));
      delete $1;
    }
    | condition AND condition_list {
      $$ = $3;
      // 标记当前条件使用 AND 连接到下一个条件
      $1->conjunction = ConditionConjunction::AND;
      // 这里将新条件放置到 vector 末尾，会将 where 条件的顺序反转
      $$->emplace_back(std::move(*$1));
      delete $1;
    }
    // 新增 OR 连接
    | condition OR condition_list {
      $$ = $3;
      // 标记当前条件使用 OR 连接到下一个条件
      $1->conjunction = ConditionConjunction::OR;
      $$->emplace_back(std::move(*$1));
      delete $1;
    }
    ;

condition:
// 注意可能出现 comp_op 是 IS 或 IS NOT 时，右侧不是 NULL 的情况，这时在 comparisonexpr 中报错处理。当前的实现，如果右侧表达式输入内容不是 NULL，但运算结果是 NULL（比如除0），也是可以的。
    expression comp_op expression
    {
      $$ = new ConditionSqlNode;
      $$->comp = $2;
      
      // 设置左右表达式
      $$->left_expr = unique_ptr<Expression>($1);
      $$->right_expr = unique_ptr<Expression>($3);
    }
    // 限定 IN/NOT IN/EXISTS/NOT EXISTS 后面只能跟子查询，所以不采用后面也是 expression 的解析方式。
    | expression IN LBRACE select_stmt RBRACE
    {
      $$ = new ConditionSqlNode;
      $$->comp = IN_OP;
      $$->left_expr = unique_ptr<Expression>($1);
      // 将 select_stmt 包装为 UnboundSubQueryExpr
      $$->right_expr = unique_ptr<Expression>(new UnboundSubQueryExpr($4));
    }
    | expression IN LBRACE value_list RBRACE
    {
      $$ = new ConditionSqlNode;
      $$->comp = IN_OP;
      $$->left_expr = unique_ptr<Expression>($1);
      // 将 value_list 包装为 ValueListExpr
      $$->right_expr = unique_ptr<Expression>(new ValueListExpr(std::move(*$4)));
      delete $4;
    }
    | expression NOT IN LBRACE select_stmt RBRACE
    {
      $$ = new ConditionSqlNode;
      $$->comp = NOT_IN_OP;
      $$->left_expr = unique_ptr<Expression>($1);
      $$->right_expr = unique_ptr<Expression>(new UnboundSubQueryExpr($5));
    }
    | expression NOT IN LBRACE value_list RBRACE
    {
      $$ = new ConditionSqlNode;
      $$->comp = NOT_IN_OP;
      $$->left_expr = unique_ptr<Expression>($1);
      // 将 value_list 包装为 ValueListExpr
      $$->right_expr = unique_ptr<Expression>(new ValueListExpr(std::move(*$5)));
      delete $5;
    }
    | EXISTS LBRACE select_stmt RBRACE
    {
      $$ = new ConditionSqlNode;
      $$->comp = EXISTS_OP;
      $$->left_expr = nullptr;  // EXISTS 没有左表达式
      $$->right_expr = unique_ptr<Expression>(new UnboundSubQueryExpr($3));
    }
    | NOT EXISTS LBRACE select_stmt RBRACE
    {
      $$ = new ConditionSqlNode;
      $$->comp = NOT_EXISTS_OP;
      $$->left_expr = nullptr;
      $$->right_expr = unique_ptr<Expression>(new UnboundSubQueryExpr($4));
    }
    // MATCH ... AGAINST ... 被视为一个返回布尔值的表达式
    | MATCH_T LBRACE expression RBRACE AGAINST_T LBRACE expression RBRACE
    {
      $$ = new ConditionSqlNode;
      $$->comp = NO_OP; // 标记这不是一个标准的比较
      // 将 ExprMatchAgainst 作为左表达式
      $$->left_expr = make_unique<ExprMatchAgainst>(unique_ptr<Expression>($3), unique_ptr<Expression>($7));
      $$->right_expr = nullptr; // 右表达式为空
    }
    ;

comp_op:
      EQ { $$ = EQUAL_TO; }
    | LT { $$ = LESS_THAN; }
    | GT { $$ = GREAT_THAN; }
    | LE { $$ = LESS_EQUAL; }
    | GE { $$ = GREAT_EQUAL; }
    | NE { $$ = NOT_EQUAL; }
    | IS { $$ = IS_NULL; }
    | IS NOT { $$ = IS_NOT_NULL; }
    ;

// your code here
group_by:
    /* empty */
    {
      $$ = nullptr;
    }
    | GROUP BY expression_list
    {
      // group by 的表达式范围与select查询值的表达式范围是不同的，比如group by不支持 *
      // 但是这里没有处理。
      $$ = $3;
    }
    ;
// 添加 having 子句支持
having:
    /* empty */
    {
      $$ = nullptr;
    }
    | HAVING condition_list
    {
      // HAVING 子句的条件列表，通常包含聚合函数
      $$ = $2;
    }
    ;
order_by:
    /* empty */
    {
      $$ = nullptr;
    }
    | ORDER BY order_by_list
    {
      $$ = $3;
    }
    ;

order_by_list:
    order_by_item
    {
      $$ = new vector<OrderByNode>;
      $$->emplace_back(std::move(*$1));
      delete $1;
    }
    | order_by_item COMMA order_by_list
    {
      if ($3 != nullptr) {
        $$ = $3;
      } else {
        $$ = new vector<OrderByNode>;
      }
      $$->emplace($$->begin(), std::move(*$1));
      delete $1;
    }
    ;

limit:
    /* empty */
    {
      $$ = -1;
    }
    | LIMIT NUMBER
    {
      $$ = $2;
    }
    ;

order_by_item:
    expression opt_order_direction
    {
      $$ = new OrderByNode;
      $$->expr = unique_ptr<Expression>($1);
      $$->is_asc = ($2 == 1);  // 1 表示 ASC，0 表示 DESC
    }
    ;

opt_order_direction:
    /* empty */
    {
      $$ = 1;  // 默认升序
    }
    | ASC
    {
      $$ = 1;  // 升序
    }
    | DESC
    {
      $$ = 0;  // 降序
    }
    ;
load_data_stmt:
    LOAD DATA INFILE SSS INTO TABLE identifier fields_terminated_by enclosed_by
    {
      char *tmp_file_name = common::substr($4, 1, strlen($4) - 2);
      
      $$ = new ParsedSqlNode(SCF_LOAD_DATA);
      $$->load_data.relation_name = $7;
      $$->load_data.file_name = tmp_file_name;
      if ($8 != nullptr) {
        char *tmp = common::substr($8,1,strlen($8)-2);
        $$->load_data.terminated = $8;
        free(tmp);
      }
      if ($9 != nullptr) {
        char *tmp = common::substr($9,1,strlen($9)-2);
        $$->load_data.enclosed = $9;
        free(tmp);
      }
      free(tmp_file_name);
    }
    ;

fields_terminated_by:
    /* empty */
    {
      $$ = nullptr;
    }
    | FIELDS TERMINATED BY SSS
    {
      $$ = $4;
    };

enclosed_by:
    /* empty */
    {
      $$ = nullptr;
    }
    | ENCLOSED BY SSS
    {
      $$ = $3;
    };

explain_stmt:
    EXPLAIN command_wrapper
    {
      $$ = new ParsedSqlNode(SCF_EXPLAIN);
      $$->explain.sql_node = unique_ptr<ParsedSqlNode>($2);
    }
    ;

set_variable_stmt:
    SET identifier EQ value
    {
      $$ = new ParsedSqlNode(SCF_SET_VARIABLE);
      $$->set_variable.name  = $2;
      $$->set_variable.value = *$4;
      delete $4;
    }
    ;

opt_semicolon: /*empty*/
    | SEMICOLON
    ;
%%
//_____________________________________________________________________
extern void scan_string(const char *str, yyscan_t scanner);

int sql_parse(const char *s, ParsedSqlResult *sql_result) {
  yyscan_t scanner;
  std::vector<char *> allocated_strings;
  yylex_init_extra(static_cast<void*>(&allocated_strings),&scanner);
  scan_string(s, scanner);
  // 传入 yyparse 的参数在所有动作代码块中均可访问，s 即 sql_string 
  int result = yyparse(s, sql_result, scanner);
  // 释放所有通过 common::substr 分配的字符串内存，包括解析过程中用到的 ID、SSS 等
  for (char *ptr : allocated_strings) {
    free(ptr);
  }
  allocated_strings.clear();

  yylex_destroy(scanner);
  return result;
}