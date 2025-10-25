/* Copyright (c) 2021 Xie Meiyi(xiemeiyi@hust.edu.cn) and OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "storage/table/lsm_table_engine.h"
#include "storage/record/heap_record_scanner.h"
#include "common/log/log.h"
#include "storage/index/bplus_tree_index.h"
#include "storage/common/meta_util.h"
#include "storage/db/db.h"
#include "storage/record/lsm_record_scanner.h"
#include "storage/common/codec.h"
#include "storage/trx/lsm_mvcc_trx.h"
// 在 lsm_table_engine.cpp 文件顶部添加 C++17 filesystem 头文件
#include <filesystem>

RC LsmTableEngine::insert_record(Record &record)
{
  RC rc = RC::SUCCESS;
  // TODO: set auto increment id, and keep durability.
  // TODO: support set primary key as a part of lsm_key.
  bytes lsm_key;
  Codec::encode(table_->table_id(), inc_id_.fetch_add(1), lsm_key);
  rc = lsm_->put(string_view((char *)lsm_key.data(), lsm_key.size()), string_view(record.data(), record.len()));
  return rc;
}

RC LsmTableEngine::get_record_scanner(RecordScanner *&scanner, Trx *trx, ReadWriteMode mode)
{
  scanner = new LsmRecordScanner(table_, db_->lsm(), trx);
  RC rc = scanner->open_scan();
  if (rc != RC::SUCCESS) {
    LOG_ERROR("failed to open scanner. rc=%s", strrc(rc));
  }
  return rc;
}

RC LsmTableEngine::update_record_inplace(const Record &record)
{
  // 对于 LSM-Tree 引擎，“原地更新”的实现方式是使用相同的键（key）
  // 写入一个新的值。这个新版本的数据在读取时会覆盖旧版本。
  // 我们假设 LsmRecordScanner 在读取记录时已经将 LSM-key 填充到了 record.key() 中。
  const string &lsm_key = record.key();
  if (lsm_key.empty()) {
    // 如果记录没有 key，说明上游逻辑存在错误，因为被更新的记录必须有 key。
    LOG_WARN("LSM update failed: record being updated has no key.");
    return RC::INVALID_ARGUMENT;
  }

  // 调用 lsm->put()，用新记录的数据覆盖旧键的值。
  return lsm_->put(string_view(lsm_key), string_view(record.data(), record.len()));
}

RC LsmTableEngine::open()
{
  return RC::UNIMPLEMENTED;
}

RC LsmTableEngine::drop_physical_files()
{
  // LSM引擎将所有表的数据存储在共享的LSM树中，没有独立的物理文件。
  // 删除表的逻辑需要遍历并删除LSM树中所有属于此table_id的键值对。
  // 这是一个复杂的操作，在这里我们假设它由一个更高层的清理程序处理或暂不实现。
  // 因此，此函数仅记录一条信息，表示没有独立文件需要删除。
  LOG_INFO("LSM table '%s' does not have separate physical files to drop.", table_meta_->name());
  
  // TODO: Implement key-value deletion logic from the shared ObLsm instance if needed.
  
  return RC::SUCCESS;
}

RC LsmTableEngine::update_record(const Record &old_record, Record &new_record, Trx *trx)
{
  // TODO: 将来需要为 LSM 存储引擎实现真正的更新逻辑。
  // 目前，我们只返回 UNSUPPORTED 以便项目能够成功编译。
  LOG_WARN("Update operation for LSM-Tree engine is not yet implemented.");
  return RC::UNSUPPORTED;
}