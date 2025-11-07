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
// Created by Meiyi & Wangyunlai on 2021/5/11.
//

#pragma once

#include <stddef.h>
#include <vector>

#include "common/sys/rc.h"
#include "storage/field/field_meta.h"
#include "storage/index/index_meta.h"
#include "storage/record/record_manager.h"
#include "storage/index/bplus_tree.h" // 为了使用 BplusTreeOperationType

class IndexScanner;

/**
 * @brief 索引
 * @defgroup Index
 * @details 索引可能会有很多种实现，比如B+树、哈希表等，这里定义了一个基类，用于描述索引的基本操作。
 */

/**
 * @brief 索引基类
 * @ingroup Index
 */
class Index
{
public:
  Index()          = default;
  virtual ~Index() = default;

  virtual RC create(Table *table,
      const char *file_name,
      const IndexMeta &index_meta,
      const std::vector<const FieldMeta *> &field_metas)
  {
    return RC::UNSUPPORTED;
  }
  virtual RC open(Table *table,
      const char *file_name,
      const IndexMeta &index_meta,
      const std::vector<const FieldMeta *> &field_metas)
  {
    return RC::UNSUPPORTED;
  }

  virtual bool is_vector_index() { return false; }

  const IndexMeta &index_meta() const { return index_meta_; }

  /**
   * @brief 获取可修改的索引元数据 (用于更新统计信息等)
   */
  IndexMeta &index_meta() { return index_meta_; }
  
  const std::vector<const FieldMeta *> &field_metas() const { return field_metas_; }

  /**
   * @brief 插入一条数据
   *
   * @param record 插入的记录，当前假设记录是定长的
   * @param[out] rid    插入的记录的位置
   */
  // virtual RC insert_entry(const char *record, const RID *rid) = 0;
  // 添加 docLength (词元数量) 作为 out-param
  virtual RC insert_entry(const char *record, const RID *rid, int &docLength) = 0;

  /**
   * @brief 删除一条数据
   *
   * @param record 删除的记录，当前假设记录是定长的
   * @param[in] rid   删除的记录的位置
   */
  // virtual RC delete_entry(const char *record, const RID *rid) = 0;
  // 添加 docLength (词元数量) 作为 out-param
  virtual RC delete_entry(const char *record, const RID *rid, int &docLength) = 0;

  /**
   * @brief 创建一个索引数据的扫描器
   *
   * @param left_key 要扫描的左边界
   * @param left_len 左边界的长度
   * @param left_inclusive 是否包含左边界
   * @param right_key 要扫描的右边界
   * @param right_len 右边界的长度
   * @param right_inclusive 是否包含右边界
   */
  virtual IndexScanner *create_scanner(const char *left_key, int left_len, bool left_inclusive, const char *right_key,
      int right_len, bool right_inclusive) = 0;

  /**
   * @brief 同步索引数据到磁盘
   *
   */
  virtual RC sync() = 0;

  /**
   * @brief 检查一次更新操作是否会违反唯一性约束
   * @details
   * 在执行更新前调用此函数。它会检查 new_record 的键是否存在于索引中。
   * 如果存在，它还会进一步判断该键是否属于正在被更新的 old_record。
   * 只有当新键与一个完全不同的记录冲突时，才返回 DUPLICATE_KEY 错误。
   *
   * @param new_record 更新后的记录。
   * @param old_record 更新前的原始记录（主要用于获取其RID）。
   * @return RC::SUCCESS 如果没有冲突。
   * @return RC::RECORD_DUPLICATE_KEY 如果存在唯一性冲突。
   * @return 其他错误码表示查询过程中发生错误。
   */
  virtual RC check_unique_conflict(const Record &new_record, const Record &old_record) = 0;

  virtual RC get_entry(const char *key, int key_len, std::list<RID> &rids) = 0;

  const std::vector<const FieldMeta *> &get_field_metas() const { return field_metas_; }

protected:
  RC init(const IndexMeta &index_meta, const std::vector<const FieldMeta *> &field_metas);

protected:
  IndexMeta                         index_meta_;  ///< 索引的元数据
  std::vector<const FieldMeta *>    field_metas_; ///< 参与索引的字段元数据
};

/**
 * @brief 索引扫描器
 * @ingroup Index
 */
class IndexScanner
{
public:
  IndexScanner()          = default;
  virtual ~IndexScanner() = default;

  /**
   * 遍历元素数据
   * 如果没有更多的元素，返回RECORD_EOF
   */
  virtual RC next_entry(RID *rid) = 0;  
  virtual RC destroy()            = 0;
};
