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
// Created by WangYunlai on 2022/07/01.
//

#include "sql/operator/project_physical_operator.h"
#include "common/log/log.h"
#include "storage/record/record.h"
#include "storage/table/table.h"

using namespace std;

ProjectPhysicalOperator::ProjectPhysicalOperator(vector<unique_ptr<Expression>> &&expressions)
  : expressions_(std::move(expressions)), tuple_(expressions_)
{
}

RC ProjectPhysicalOperator::open(Trx *trx) { return open(trx, nullptr); }

RC ProjectPhysicalOperator::open(Trx *trx, Tuple *outer_tuple)
{
  if (children_.empty()) {
    return RC::SUCCESS;
  }

  if(outer_tuple) {
    // JoinedTuple 仅包含左右两个指针，适合在此处使用，用于连接外部tuple和当前tuple，在子查询中传递给表达式计算
    joined_tuple_ = make_unique<JoinedTuple>();
    joined_tuple_->set_right(outer_tuple);
  }

  PhysicalOperator *child = children_[0].get();
  RC                rc    = child->open(trx, outer_tuple);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to open child operator: %s", strrc(rc));
    return rc;
  }

  return RC::SUCCESS;
}

RC ProjectPhysicalOperator::next()
{
  // 对于无表的 select，要确保 next 函数返回 SUCCESS 一次，才能成功执行。而对于有表的select，若其 children_ 为空，可能是因为谓词优化发现所有条件恒为假，而把子算子删除了，此时不能让 next 返回 SUCCESS，如果返回 SUCCESS ，意味着存在结果，这是不正确的。
  if (!nexted && children_.empty() && !ever_had_child_) {
    nexted = true;
    return RC::SUCCESS;
  }
  if (children_.empty()) {
    return RC::RECORD_EOF;
  }
  return children_[0]->next();
}

RC ProjectPhysicalOperator::close()
{
  if (!children_.empty()) {
    children_[0]->close();
  }
  return RC::SUCCESS;
}
Tuple *ProjectPhysicalOperator::current_tuple()
{
  Tuple *base_tuple = nullptr;
  
  // children 可能为空，此时是 无表 select 场景
  if (!children_.empty()) {
    base_tuple = children_[0]->current_tuple();
    // 考虑子查询场景存在外部 tuple 的情况
    if (joined_tuple_) {
      joined_tuple_->set_left(base_tuple);
      base_tuple = joined_tuple_.get();
    }
  } else if (joined_tuple_) {
    base_tuple = joined_tuple_->right();
  }
  
  if (base_tuple) {
    tuple_.set_tuple(base_tuple);
  }
  
  return &tuple_;
}

RC ProjectPhysicalOperator::tuple_schema(TupleSchema &schema) const
{
  for (const unique_ptr<Expression> &expression : expressions_) {
    // 若有别名，则使用别名
    if(expression->alias() && strlen(expression->alias()) > 0) {
      schema.append_cell(expression->alias());
      continue;
    }
    schema.append_cell(expression->name());
  }
  return RC::SUCCESS;
}