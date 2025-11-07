/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#pragma once

#include "sql/operator/physical_operator.h"
#include "sql/parser/parse.h"
#include "sql/expr/expression.h"
#include "common/value.h"
#include <unordered_map>
#include <vector>

/**
 * @brief Hash Join 算子
 * @ingroup PhysicalOperator
 * @details 使用哈希表实现的连接算子，分为构建阶段和探测阶段
 * 构建阶段：扫描右表（构建端），为每个连接键建立哈希表
 * 探测阶段：扫描左表（探测端），在哈希表中查找匹配的记录
 */
class HashJoinPhysicalOperator : public PhysicalOperator
{
public:
  HashJoinPhysicalOperator();
  virtual ~HashJoinPhysicalOperator() = default;

  PhysicalOperatorType type() const override { return PhysicalOperatorType::HASH_JOIN; }

  OpType get_op_type() const override { return OpType::INNERHASHJOIN; }

  RC     open(Trx *trx) override;
  RC     open(Trx *trx, Tuple *outer_tuple) override;
  RC     next() override;
  RC     close() override;
  Tuple *current_tuple() override;

  /**
   * @brief 设置连接条件
   * @param predicates 连接条件表达式列表
   */
  void set_predicates(vector<unique_ptr<Expression>> &&predicates) { predicates_ = std::move(predicates); }

private:
  /**
   * @brief 构建阶段：扫描右表，建立哈希表
   * @return RC
   */
  RC build_hash_table();

  /**
   * @brief 从连接条件中提取左右表的连接键表达式
   * @param left_keys 左表连接键表达式列表
   * @param right_keys 右表连接键表达式列表
   * @return RC
   */
  RC extract_join_keys(vector<Expression *> &left_keys, vector<Expression *> &right_keys);

  /**
   * @brief 计算tuple的哈希值
   * @param tuple 待计算的tuple
   * @param key_exprs 用于计算哈希的键表达式列表
   * @param hash_value 输出的哈希值
   * @return RC
   */
  RC compute_hash(Tuple *tuple, const vector<Expression *> &key_exprs, size_t &hash_value);

  /**
   * @brief 检查两个tuple的连接键是否匹配
   * @param left_tuple 左表tuple
   * @param right_tuple 右表tuple
   * @param result 匹配结果
   * @return RC
   */
  RC keys_match(Tuple *left_tuple, Tuple *right_tuple, bool &result);

  /**
   * @brief 对当前的 joined tuple 进行非等值连接条件过滤
   * @param result 过滤结果，true 表示通过过滤
   * @return RC
   */
  RC filter_non_equi_conditions(bool &result);

private:
  Trx *trx_ = nullptr;

  PhysicalOperator *left_  = nullptr;  ///< 左表（探测端）
  PhysicalOperator *right_ = nullptr;  ///< 右表（构建端）

  Tuple      *left_tuple_  = nullptr;
  Tuple      *right_tuple_ = nullptr;
  JoinedTuple joined_tuple_;

  //! 连接条件表达式列表
  vector<unique_ptr<Expression>> predicates_;

  //! 等值连接的左右键表达式
  vector<Expression *> left_join_keys_;
  vector<Expression *> right_join_keys_;

  //! 非等值连接条件（如果有）
  vector<Expression *> non_equi_predicates_;

  //! 哈希表：key为右表连接键的哈希值，value为右表tuple列表
  //! 使用 ValueListTuple 存储右表的数据副本
  unordered_map<size_t, vector<unique_ptr<ValueListTuple>>> hash_table_;

  //! 当前正在探测的哈希桶
  vector<unique_ptr<ValueListTuple>> *current_bucket_       = nullptr;
  size_t                              current_bucket_index_ = 0;  ///< 当前桶内的位置

  bool build_done_ = false;  ///< 哈希表是否已构建完成

  Tuple *outer_tuple_ = nullptr;  ///< 外部 tuple，用于子查询场景
};