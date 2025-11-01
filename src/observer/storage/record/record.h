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
// Created by Wangyunlai on 2022/5/4.
//

#pragma once

#include <stddef.h>

#include "common/log/log.h"
#include "common/sys/rc.h"
#include "common/types.h"
#include "common/lang/vector.h"
#include "common/lang/sstream.h"
#include "common/lang/limits.h"
#include "common/lang/bitmap.h"
#include "storage/field/field_meta.h"
#include "storage/index/index_meta.h"
#include "storage/buffer/page.h" // 1. 确保包含了 BP_INVALID_PAGE_NUM 的定义

class Field;

/**
 * @brief 标识一个记录的位置
 * 一个记录是放在某个文件的某个页面的某个槽位。这里不记录文件信息，记录页面和槽位信息
 */
struct RID
{
  PageNum page_num;  // record's page number
  SlotNum slot_num;  // record's slot number

  // 2. 定义一个常量，消除魔数 "-1"
  static constexpr SlotNum INVALID_SLOT = -1;

  // 3. 修改默认构造函数，确保 RID 在创建时就是无效的
  RID() : page_num(BP_INVALID_PAGE_NUM), slot_num(INVALID_SLOT) {}

  // 4. 保留您已有的构造函数
  RID(const PageNum _page_num, const SlotNum _slot_num) : page_num(_page_num), slot_num(_slot_num) {}

  // 5. 添加核心的 is_valid() 方法
  bool is_valid() const {
    // 一个有效的 RID 必须同时拥有有效的页号和槽位号
    return page_num != BP_INVALID_PAGE_NUM && slot_num != INVALID_SLOT;
  }

  // 6. [推荐] 添加一个静态工厂方法，用于生成无效的RID，提高代码可读性
  static RID invalid() {
    return {BP_INVALID_PAGE_NUM, INVALID_SLOT};
  }

  const string to_string() const
  {
    stringstream ss;
    ss << "PageNum:" << page_num << ", SlotNum:" << slot_num;
    return ss.str();
  }

  bool operator==(const RID &other) const { return page_num == other.page_num && slot_num == other.slot_num; }

  bool operator!=(const RID &other) const { return !(*this == other); }

  static int compare(const RID *rid1, const RID *rid2)
  {
    int page_diff = rid1->page_num - rid2->page_num;
    if (page_diff != 0) {
      return page_diff;
    } else {
      return rid1->slot_num - rid2->slot_num;
    }
  }

  /**
   * 返回一个不可能出现的最小的RID
   * 虽然page num 0和slot num 0都是合法的，但是page num 0通常用于存放meta数据，所以对数据部分来说都是
   * 不合法的. 这里在bplus tree中查找时会用到。
   */
  static RID *min()
  {
    static RID rid{0, 0};
    return &rid;
  }

  /**
   * @brief 返回一个“最大的”RID
   * 我们假设page num和slot num都不会使用对应数值类型的最大值
   */
  static RID *max()
  {
    static RID rid{numeric_limits<PageNum>::max(), numeric_limits<SlotNum>::max()};
    return &rid;
  }
};

struct RIDHash
{
  size_t operator()(const RID &rid) const noexcept
  {
    return hash<PageNum>()(rid.page_num) ^ hash<SlotNum>()(rid.slot_num);
  }
};

/**
 * @brief 表示一个记录
 * @details 当前的记录都是连续存放的空间（内存或磁盘上）。
 * 为了提高访问的效率，record通常直接记录指向页面上的内存，但是需要保证访问这种数据时，拿着锁资源。
 * 为了方便，也提供了复制内存的方法。可以参考set_data_owner
 * @note 可以拆分成两种实现，一个是需要自己管理内存的，一个是不需要自己管理内存的。
 */
class Record
{
public:
  Record() = default;
  ~Record()
  {
    if (owner_ && data_ != nullptr) {
      free(data_);
      data_ = nullptr;
    }
  }

  Record(const Record &other)
  {
    rid_   = other.rid_;
    key_   = other.key_;
    data_  = other.data_;
    len_   = other.len_;
    owner_ = other.owner_;

    if (other.owner_) {
      char *tmp = (char *)malloc(other.len_);
      ASSERT(nullptr != tmp, "failed to allocate memory. size=%d", other.len_);
      memcpy(tmp, other.data_, other.len_);
      data_ = tmp;
    }
  }

  Record &operator=(const Record &other)
  {
    if (this == &other) {
      return *this;
    }

    if (!owner_ || len_ != other.len_) {
      this->~Record();
      new (this) Record(other);
      return *this;
    }
    this->rid_ = other.rid_;
    this->key_ = other.key_;
    memcpy(data_, other.data_, other.len_);
    return *this;
  }

  Record(Record &&other)
  {
    rid_ = other.rid_;
    key_ = other.key_;
    if (!other.owner_) {
      data_        = other.data_;
      len_         = other.len_;
      other.data_  = nullptr;
      other.len_   = 0;
      this->owner_ = false;
    } else {
      data_        = other.data_;
      len_         = other.len_;
      other.data_  = nullptr;
      other.len_   = 0;
      this->owner_ = true;
    }
  }

  Record &operator=(Record &&other)
  {
    if (this == &other) {
      return *this;
    }

    this->~Record();
    new (this) Record(std::move(other));
    return *this;
  }

  void set_data(char *data, int len = 0)
  {
    this->data_ = data;
    this->len_  = len;
  }
  void set_data_owner(char *data, int len)
  {
    ASSERT(len != 0, "the len of data should not be 0");
    this->~Record();

    this->data_  = data;
    this->len_   = len;
    this->owner_ = true;
  }

  RC copy_data(const char *data, int len)
  {
    ASSERT(len!= 0, "the len of data should not be 0");
    char *tmp = (char *)malloc(len);
    if (nullptr == tmp) {
      LOG_WARN("failed to allocate memory. size=%d", len);
      return RC::NOMEM;
    }

    memcpy(tmp, data, len);
    set_data_owner(tmp, len);
    return RC::SUCCESS;
  }

  RC new_record(int len)
  {
    ASSERT(len!= 0, "the len of data should not be 0");
    char *tmp = (char *)malloc(len);
    if (nullptr == tmp) {
      LOG_WARN("failed to allocate memory. size=%d", len);
      return RC::NOMEM;
    }
    set_data_owner(tmp, len);
    return RC::SUCCESS;
  }

// record.h
// 原 set_field 函数
// RC set_field(int field_offset, int field_len, const char *data, int data_len)
// {
//   if (!owner_) {
//     LOG_ERROR("cannot set field when record does not own the memory");
//     return RC::INTERNAL;
//   }
//   if (field_offset + field_len > len_) {
//     LOG_ERROR("invalid offset or length. offset=%d, length=%d, total length=%d", field_offset, field_len, len_);
//     return RC::INVALID_ARGUMENT;
//   }

//   // 1. 计算真正需要拷贝的长度，取 字段定义长度 和 新数据实际长度 的较小值
//   int copy_len = std::min(field_len, data_len);
  
//   // 2. 【正确实现】使用 data_ + field_offset 作为目标地址，而不是修改 data_
//   memcpy(data_ + field_offset, data, copy_len);

//   // 3. (可选但推荐) 如果字段是定长的，且新数据比字段短，用'\0'填充剩余部分
//   //    这可以清除旧数据残留，保证数据清洁
//   if (copy_len < field_len) {
//     memset(data_ + field_offset + copy_len, 0, field_len - copy_len);
//   }
  
//   return RC::SUCCESS;
// }

// 目前这个函数只在 update 物理算子中被调用，用于更新记录的字段数据
  RC set_field(const FieldMeta &field_meta, const Value &value, int total_field_num)
  {
    if (!owner_) {
      LOG_ERROR("cannot set field when record does not own the memory");
      return RC::INTERNAL;
    }

    int field_offset = field_meta.offset();
    int field_len    = field_meta.len();

    if (field_offset + field_len > len_) {
      LOG_ERROR("invalid offset or length. offset=%d, length=%d, total length=%d", 
              field_offset, field_len, len_);
      return RC::INVALID_ARGUMENT;
    }

    // 1. 获取空值位图并初始化
    common::Bitmap null_bitmap(data_, total_field_num);

    // 2. 检查value是否为NULL
    if (value.is_null()) {
      // 2.1 如果字段不允许为空,返回错误
      if (!field_meta.nullable()) {
        LOG_ERROR("field %s does not allow NULL value", field_meta.name());
        return RC::INVALID_ARGUMENT;
      }

      // 2.2 设置空值位图对应位为1(表示该字段为NULL)
      // 这是通过 field_id 来定位空值位图中的位，因为 field_id 从 0 开始标识用户字段，系统隐藏列的 field_id 为负数
      null_bitmap.set_bit(field_meta.field_id());
      // 2.3 清空字段数据区域(可选,保持数据清洁)
      //  使用最小值填充字段数据区域
      Value min_value;
      if (field_meta.type() == AttrType::CHARS || field_meta.type() == AttrType::TEXTS) {
        min_value.set_string(string(field_meta.len(), '\0').c_str(), field_meta.len());
      } else {
        Value::get_min_value(field_meta.type(), min_value);
      }
      const char *min_data = min_value.data();
      int         min_len  = min_value.length();
      int copy_len = std::min(field_len, min_len);
      memcpy(data_ + field_offset, min_data, copy_len);
    } else {
      // 3. 非空值处理
      // 3.1 清除空值位图对应位(设置为0,表示该字段非NULL)
      null_bitmap.clear_bit(field_meta.field_id());

      // 3.2 获取实际要拷贝的数据
      const char *value_data = value.data();
      int         value_len  = value.length();

      // 3.3 计算实际拷贝长度(取字段定义长度和数据实际长度的较小值)
      int copy_len = std::min(field_len, value_len);

      // 3.4 将数据拷贝到记录的字段位置
      memcpy(data_ + field_offset, value_data, copy_len);

      // 3.5 如果字段定义长度大于实际数据长度,用0填充剩余部分
      if (copy_len < field_len) {
        memset(data_ + field_offset + copy_len, 0, field_len - copy_len);
      }
    }

    return RC::SUCCESS;
  }

  RC reset_filed(int field_offset, int field_len)
  {
    if (!owner_) {
      LOG_ERROR("cannot set field when record does not own the memory");
      return RC::INTERNAL;
    }
    if (field_offset + field_len > len_) {
      LOG_ERROR("invalid offset or length. offset=%d, length=%d, total length=%d", field_offset, field_len, len_);
      return RC::INVALID_ARGUMENT;
    }

    memset(data_ + field_offset, 0, field_len);
    return RC::SUCCESS;
  }

  char       *data() { return this->data_; }
  const char *data() const { return this->data_; }
  int         len() const { return this->len_; }

  void set_rid(const RID &rid) { this->rid_ = rid; }
  void set_rid(const PageNum page_num, const SlotNum slot_num)
  {
    this->rid_.page_num = page_num;
    this->rid_.slot_num = slot_num;
  }

  RID          &rid() { return rid_; }
  const RID    &rid() const { return rid_; }
  void          set_key(const string &key) { key_ = key; }
  const string &key() const { return key_; }

private:
  RID    rid_;
  string key_;  //// 记录的主键，用于 lsm-tree 引擎，需要考虑重构 Record
  char  *data_  = nullptr;
  int    len_   = 0;      /// 如果不是record自己来管理内存，这个字段可能是无效的
  bool   owner_ = false;  /// 表示当前是否由record来管理内存
};
