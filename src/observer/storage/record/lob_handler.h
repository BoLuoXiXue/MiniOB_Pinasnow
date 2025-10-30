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

#include <map>
#include <mutex>

#include "common/lang/mutex.h"
#include "common/lang/sstream.h"
#include "common/types.h"
#include "common/type/lob_ref.h"
#include "storage/persist/persist.h"

/**
 * @brief 管理LOB文件中的 LOB(Large Object) 对象
 * @ingroup RecordManager
 */
class LobFileHandler
{
public:
  LobFileHandler() {}

  ~LobFileHandler() { close_file(); }

  RC create_file(const char *file_name);

  RC open_file(const char *file_name);

  RC close_file();

  RC remove_file(const char *file_name);

  RC insert_data(int64_t &offset, int64_t length, const char *data);

  RC delete_data(const LobRef &lob_ref);

  RC delete_data(int64_t offset, int64_t length);

  RC get_data(int64_t offset, int64_t length, char *data) { return file_.read_at(offset, length, data); }

private:
  void add_free_block_unlocked(int64_t offset, int64_t length);

  bool allocate_from_free(int64_t length, int64_t &offset);

private:
  PersistHandler              file_;
  std::map<int64_t, int64_t>  free_blocks_;
  std::mutex                  mutex_;
};