#!/bin/sh
flex --outfile=lex_sql.cpp --header-file=lex_sql.h lex_sql.l 
bison --defines=yacc_sql.hpp --output=yacc_sql.cpp yacc_sql.y
# 下面的命令可以生成解析冲突的反例警告
# bison --defines=yacc_sql.hpp --output=yacc_sql.cpp yacc_sql.y -Wcounterexamples
# `which bison` -d --output=yacc_sql.cpp yacc_sql.y

# 这里保存一些 yacc_sql.y 中被修改掉的原代码，以备不时之需
# 1、关于 condition 语法规则的原代码
# condition:
#     rel_attr comp_op value
#     {
#       $$ = new ConditionSqlNode;
#       $$->left_is_attr = 1;
#       $$->left_attr = *$1;
#       $$->right_is_attr = 0;
#       $$->right_value = *$3;
#       $$->comp = $2;

#       delete $1;
#       delete $3;
#     }
#     | value comp_op value 
#     {
#       $$ = new ConditionSqlNode;
#       $$->left_is_attr = 0;
#       $$->left_value = *$1;
#       $$->right_is_attr = 0;
#       $$->right_value = *$3;
#       $$->comp = $2;

#       delete $1;
#       delete $3;
#     }
#     | rel_attr comp_op rel_attr
#     {
#       $$ = new ConditionSqlNode;
#       $$->left_is_attr = 1;
#       $$->left_attr = *$1;
#       $$->right_is_attr = 1;
#       $$->right_attr = *$3;
#       $$->comp = $2;

#       delete $1;
#       delete $3;
#     }
#     | value comp_op rel_attr
#     {
#       $$ = new ConditionSqlNode;
#       $$->left_is_attr = 0;
#       $$->left_value = *$1;
#       $$->right_is_attr = 1;
#       $$->right_attr = *$3;
#       $$->comp = $2;

#       delete $1;
#       delete $3;
#     }
#     ;