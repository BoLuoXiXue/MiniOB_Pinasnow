%top{
/*
这里的代码会被复制到lex_sql.cpp的最开始位置
定义yy_size_t的原因是因为flex生成的代码，会使用yy_size_t与其他类型的数字
做比较，导致编译报警
*/
#define YY_TYPEDEF_YY_SIZE_T
typedef int yy_size_t;

/* 参考生成的lex_sql.cpp代码，这个宏定义会放在每次运行yylex()最开始的地方，即每次解析 TOken 之前执行的代码。这里是对位置信息（列号）进行初始化。 */
#define YY_USER_INIT                                         \
  yycolumn = 0;

/* 参考生成的lex_sql.cpp代码，这个宏定义会放在解析一个token之后，也就是每次解析完 Token 执行的代码 */
/* 我们在这里设置当前解析的token的位置信息yylloc（YYLTYPE 类型的变量） ，然后将 yylloc 传递给 yacc，这样在yacc中就可以使用这些信息了。这里的 yylineno 和 yyleng 是 Flex 内建变量 */
#define YY_USER_ACTION                                       \
do {                                                         \
  yylloc->first_line   = yylloc->last_line = yylineno;       \
  yylloc->first_column = yycolumn;                           \
  yylloc->last_column  = yylloc->first_column + yyleng - 1;  \
  yycolumn += yyleng;                                        \
}                                                            \
while (0);

}

%{
#include<string.h>
#include<stdio.h>
#include <vector>

/**
 * flex 代码包含三个部分，使用 %% 分隔
 * 第一个部分的代码是C代码，flex会原样复制到目标文件中
 * 第二个部分是规则部分，使用正则表达式定义一系列规则
 * 第三个部分还是C代码，flex 会复制此段代码
 */

#include "sql/parser/parse_defs.h"
#include "common/log/log.h"
#include "yacc_sql.hpp"

#ifndef register
#define register 
#endif // register

extern int atoi();
extern double atof();

#define RETURN_TOKEN(token) LOG_DEBUG("%s", #token);return token

// 用于存储字符串内容的缓冲区
static std::string string_buffer;
%}

/* Prevent the need for linking with -lfl */
%option noyywrap
%option nounput
%option noinput
%option bison-bridge
%option reentrant
/* 不区分大小写 */
%option case-insensitive
%option bison-locations

WHITE_SPACE      [\ \t\b\f]
DIGIT            [0-9]+

ID               [A-Za-z_]+[A-Za-z0-9_]*
DOT              \.
QUOTE            [\'\"]

/* 定义字符串解析状态 */
%x SINGLE_QUOTE_STR
%x DOUBLE_QUOTE_STR

/* 规则匹配的优先级：*/
/* 1. 匹配的规则长的优先 */
/* 2. 写在最前面的优先 */

/* yylval 就可以认为是 yacc 中 %union 定义的结构体(union 结构) */
/* 注意使用双引号括起来的是C++字符串字面量，而使用 Flex 正则表达式规则不需要使用双引号，所以在匹配由单引号或者双引号括起来的字符串时，使用转义字符进行处理，表示匹配一个单引号或双引号，将其作为正则表达式的一部分进行处理 */ 
/* Token 定义中，ID 放在所有关键字最后，优先级最低，确保关键字优先匹配 */
/* 由于 yytext 是 Flex 内部存放匹配到的文本的临时缓冲区，内容会不断改变，所以使用 strdup() 对其进行复制再返回指针给 yylval->cstring，而不是直接将 yytext 传递给 cstring */
%%

{WHITE_SPACE}                                        // ignore whitespace
\n                                                   ;

{DIGIT}+                           yylval->number=atoi(yytext); RETURN_TOKEN(NUMBER);
{DIGIT}+{DOT}{DIGIT}+              yylval->floats=(float)(atof(yytext)); RETURN_TOKEN(FLOAT);

";"                                     RETURN_TOKEN(SEMICOLON);
{DOT}                                   RETURN_TOKEN(DOT);
EXIT                                    RETURN_TOKEN(EXIT);
HELP                                    RETURN_TOKEN(HELP);
DESC                                    RETURN_TOKEN(DESC);
CREATE                                  RETURN_TOKEN(CREATE);
DROP                                    RETURN_TOKEN(DROP);
ALTER                                   RETURN_TOKEN(ALTER);
RENAME                                  RETURN_TOKEN(RENAME);
TO                                      RETURN_TOKEN(TO);
ADD                                     RETURN_TOKEN(ADD);
COLUMN                                  RETURN_TOKEN(COLUMN);
CHANGE                                  RETURN_TOKEN(CHANGE);
TABLE                                   RETURN_TOKEN(TABLE);
TABLES                                  RETURN_TOKEN(TABLES);
VIEW                                    RETURN_TOKEN(VIEW);
INDEX                                   RETURN_TOKEN(INDEX);
ON                                      RETURN_TOKEN(ON);
SHOW                                    RETURN_TOKEN(SHOW);
MATCH                                   RETURN_TOKEN(MATCH_T);
AGAINST                                 RETURN_TOKEN(AGAINST_T);
FULLTEXT                                RETURN_TOKEN(FULLTEXT_T);
WITH                                    RETURN_TOKEN(WITH_T);
PARSER                                  RETURN_TOKEN(PARSER_T);
SYNC                                    RETURN_TOKEN(SYNC);
SELECT                                  RETURN_TOKEN(SELECT);
UNION                                   RETURN_TOKEN(UNION);
ALL                                     RETURN_TOKEN(ALL);
CALC                                    RETURN_TOKEN(CALC);
FROM                                    RETURN_TOKEN(FROM);
WHERE                                   RETURN_TOKEN(WHERE);
AND                                     RETURN_TOKEN(AND);
OR                                      RETURN_TOKEN(OR);
INSERT                                  RETURN_TOKEN(INSERT);
INTO                                    RETURN_TOKEN(INTO);
VALUES                                  RETURN_TOKEN(VALUES);
DELETE                                  RETURN_TOKEN(DELETE);
UPDATE                                  RETURN_TOKEN(UPDATE);
UNIQUE                                  RETURN_TOKEN(UNIQUE);
SET                                     RETURN_TOKEN(SET);
BEGIN                                   RETURN_TOKEN(TRX_BEGIN);
COMMIT                                  RETURN_TOKEN(TRX_COMMIT);
ROLLBACK                                RETURN_TOKEN(TRX_ROLLBACK);
INT                                     RETURN_TOKEN(INT_T);
CHAR                                    RETURN_TOKEN(STRING_T);
FLOAT                                   RETURN_TOKEN(FLOAT_T);
DATE                                    RETURN_TOKEN(DATE_T);
TEXT                                    RETURN_TOKEN(TEXT_T);
VECTOR                                  RETURN_TOKEN(VECTOR_T);
LOAD                                    RETURN_TOKEN(LOAD);
DATA                                    RETURN_TOKEN(DATA);
INFILE                                  RETURN_TOKEN(INFILE);
EXPLAIN                                 RETURN_TOKEN(EXPLAIN);
GROUP                                   RETURN_TOKEN(GROUP);
BY                                      RETURN_TOKEN(BY);
STORAGE                                 RETURN_TOKEN(STORAGE);
FORMAT                                  RETURN_TOKEN(FORMAT);
PRIMARY                                 RETURN_TOKEN(PRIMARY);
KEY                                     RETURN_TOKEN(KEY);
ANALYZE                                 RETURN_TOKEN(ANALYZE);
FIELDS                                  RETURN_TOKEN(FIELDS);
TERMINATED                              RETURN_TOKEN(TERMINATED);
ENCLOSED                                RETURN_TOKEN(ENCLOSED);
AS                                      RETURN_TOKEN(AS);
INNER                                   RETURN_TOKEN(INNER);
JOIN                                    RETURN_TOKEN(JOIN);
LENGTH                                  RETURN_TOKEN(LENGTH);
ROUND                                   RETURN_TOKEN(ROUND);
DATE_FORMAT                             RETURN_TOKEN(DATE_FORMAT);
TOKENIZE                                RETURN_TOKEN(TOKENIZE_T);
NULL                                    RETURN_TOKEN(NULL_T);
IS                                      RETURN_TOKEN(IS);
NOT                                     RETURN_TOKEN(NOT);
HAVING                                  RETURN_TOKEN(HAVING);
ORDER                                   RETURN_TOKEN(ORDER);
ASC                                     RETURN_TOKEN(ASC);
LIMIT                                   RETURN_TOKEN(LIMIT);
EXISTS                                  RETURN_TOKEN(EXISTS);
IN                                      RETURN_TOKEN(IN);
STRING_TO_VECTOR                        RETURN_TOKEN(STRING_TO_VECTOR);
VECTOR_TO_STRING                        RETURN_TOKEN(VECTOR_TO_STRING);
TO_VECTOR                               RETURN_TOKEN(TO_VECTOR);
FROM_VECTOR                             RETURN_TOKEN(FROM_VECTOR);
DISTANCE                                RETURN_TOKEN(DISTANCE);
VECTOR_DISTANCE                         RETURN_TOKEN(VECTOR_DISTANCE);
COSINE                                  RETURN_TOKEN(COSINE);
EUCLIDEAN                               RETURN_TOKEN(EUCLIDEAN);
DOT                                     RETURN_TOKEN(DOT_PRODUCT);
{ID}                                    yylval->cstring=strdup(yytext); static_cast<std::vector<char*>*>(yyextra)->push_back(yylval->cstring); RETURN_TOKEN(ID);
"("                                     RETURN_TOKEN(LBRACE);
")"                                     RETURN_TOKEN(RBRACE);

","                                     RETURN_TOKEN(COMMA);
"="                                     RETURN_TOKEN(EQ);
"<="                                    RETURN_TOKEN(LE);
"<>"                                    RETURN_TOKEN(NE);
"!="                                    RETURN_TOKEN(NE);
"<"                                     RETURN_TOKEN(LT);
">="                                    RETURN_TOKEN(GE);
">"                                     RETURN_TOKEN(GT);

"+" |
"-" |
"*" |
"/"                                     { return yytext[0]; }

 /* 单引号字符串处理 - 支持 '' 转义和换行符 */
'                                       { 
                                          string_buffer.clear(); 
                                          string_buffer += '\'';  // 保留开头的单引号
                                          BEGIN(SINGLE_QUOTE_STR); 
                                        }
<SINGLE_QUOTE_STR>{
  ''                                    { string_buffer += "'"; }  // 双单引号转义
  '                                     { 
                                          string_buffer += '\'';  // 保留结尾的单引号
                                          BEGIN(INITIAL);
                                          yylval->cstring = strdup(string_buffer.c_str());
                                          static_cast<std::vector<char*>*>(yyextra)->push_back(yylval->cstring);
                                          RETURN_TOKEN(SSS);
                                        }
  \n                                    { 
                                          string_buffer += ' ';  // 将换行符转换为空格
                                          yylineno++; 
                                          yycolumn = 0;
                                        }
  \r                                    { string_buffer += ' '; }  // 将回车符转换为空格
  [^'\n\r]+                             { string_buffer += yytext; }
  <<EOF>>                               { 
                                          LOG_ERROR("Unterminated single-quoted string at line %d", yylineno);
                                          BEGIN(INITIAL);
                                          return -1; 
                                        }
}

 /* 双引号字符串处理 - 类似单引号处理 */
\"                                      { 
                                          string_buffer.clear();
                                          string_buffer += '\"';  // 保留开头的双引号
                                          BEGIN(DOUBLE_QUOTE_STR); 
                                        }
<DOUBLE_QUOTE_STR>{
  \"\"                                  { string_buffer += "\""; }  // 双双引号转义
  \"                                    { 
                                          string_buffer += '\"';  // 保留结尾的双引号
                                          BEGIN(INITIAL);
                                          yylval->cstring = strdup(string_buffer.c_str());
                                          static_cast<std::vector<char*>*>(yyextra)->push_back(yylval->cstring);
                                          RETURN_TOKEN(SSS);
                                        }
  \n                                    { 
                                          string_buffer += ' ';  // 将换行符转换为空格
                                          yylineno++; 
                                          yycolumn = 0;
                                        }
  \r                                    { string_buffer += ' '; }  // 将回车符转换为空格
  [^\"\n\r]+                            { string_buffer += yytext; }
  <<EOF>>                               { 
                                          LOG_ERROR("Unterminated double-quoted string at line %d", yylineno);
                                          BEGIN(INITIAL);
                                          return -1; 
                                        }
}

.                                       LOG_DEBUG("Unknown character [%c]",yytext[0]); return yytext[0];
%%

void scan_string(const char *str, yyscan_t scanner) {
  yy_switch_to_buffer(yy_scan_string(str, scanner), scanner);
}
