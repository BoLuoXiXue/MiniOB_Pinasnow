/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include <fstream>
#include <limits>

#include "storage/record/lob_handler.h"

RC LobFileHandler::create_file(const char *file_name)
{
  std::lock_guard<std::mutex> guard(mutex_);
  free_blocks_.clear();
  return file_.create_file(file_name);
}

RC LobFileHandler::open_file(const char *file_name)
{
  std::lock_guard<std::mutex> guard(mutex_);
  free_blocks_.clear();
  std::ifstream file(file_name);
  if (file.good()) {
    return file_.open_file(file_name);
  } else {
    return RC::FILE_NOT_EXIST;
  }
  return RC::INTERNAL;
}

RC LobFileHandler::close_file()
{
  std::lock_guard<std::mutex> guard(mutex_);
  free_blocks_.clear();
  return file_.close_file();
}

RC LobFileHandler::remove_file(const char *file_name)
{
  std::lock_guard<std::mutex> guard(mutex_);
  free_blocks_.clear();
  return file_.remove_file(file_name);
}

RC LobFileHandler::insert_data(int64_t &offset, int64_t length, const char *data)
{
  offset = -1;
  if (length <= 0) {
    return RC::SUCCESS;
  }

  if (length > std::numeric_limits<int>::max()) {
    return RC::INVALID_ARGUMENT;
  }

  std::lock_guard<std::mutex> guard(mutex_);

  int64_t block_offset = -1;
  if (allocate_from_free(length, block_offset)) {
    int64_t out_size = 0;
    RC rc = file_.write_at(static_cast<uint64_t>(block_offset), static_cast<int>(length), data, &out_size);
    if (OB_FAIL(rc)) {
      add_free_block_unlocked(block_offset, length);
      return rc;
    }
    if (out_size != length) {
      add_free_block_unlocked(block_offset, length);
      return RC::IOERR_WRITE;
    }
    offset = block_offset;
    return RC::SUCCESS;
  }

  RC      rc        = RC::SUCCESS;
  int64_t out_size  = 0;
  int64_t end_offset = 0;
  rc = file_.append(static_cast<int>(length), data, &out_size, &end_offset);
  if (OB_FAIL(rc)) {
    return rc;
  }
  if (out_size != length) {
    return RC::IOERR_WRITE;
  }
  offset = end_offset;
  return RC::SUCCESS;
}

RC LobFileHandler::delete_data(const LobRef &lob_ref)
{
  if (!lob_ref_valid(lob_ref)) {
    return RC::SUCCESS;
  }
  return delete_data(lob_ref.offset, lob_ref.length);
}

RC LobFileHandler::delete_data(int64_t offset, int64_t length)
{
  if (offset < 0 || length <= 0) {
    return RC::SUCCESS;
  }

  std::lock_guard<std::mutex> guard(mutex_);
  add_free_block_unlocked(offset, length);
  return RC::SUCCESS;
}

void LobFileHandler::add_free_block_unlocked(int64_t offset, int64_t length)
{
  if (length <= 0) {
    return;
  }

  auto next = free_blocks_.lower_bound(offset);

  if (next != free_blocks_.begin()) {
    auto prev = next;
    --prev;
    if (prev->first + prev->second == offset) {
      offset = prev->first;
      length += prev->second;
      free_blocks_.erase(prev);
      next = free_blocks_.lower_bound(offset);
    }
  }

  if (next != free_blocks_.end() && offset + length == next->first) {
    length += next->second;
    free_blocks_.erase(next);
  }

  free_blocks_[offset] = length;
}

bool LobFileHandler::allocate_from_free(int64_t length, int64_t &offset)
{
  for (auto it = free_blocks_.begin(); it != free_blocks_.end(); ++it) {
    if (it->second >= length) {
      offset = it->first;
      int64_t remaining_length = it->second - length;
      free_blocks_.erase(it);
      if (remaining_length > 0) {
        add_free_block_unlocked(offset + length, remaining_length);
      }
      return true;
    }
  }
  return false;
}
