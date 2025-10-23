// 新建 storage/record/record_helper.h

#pragma once

#include "storage/record/record.h"
#include "storage/table/table_meta.h"
#include "common/lang/bitmap.h"

/**
 * @brief RecordHelper 封装了对带有 Null Bitmap 的记录物理格式的操作。
 * @details
 * 新的记录物理布局如下:
 * | Null Bitmap (N bytes) | Field 1 Data | Field 2 Data | ... | Field N Data |
 * 所有与解析这种布局相关的操作都应通过此处的静态函数完成。
 */
class RecordHelper
{
public:
  /**
   * @brief 根据表的元数据计算 Null Bitmap 所需的字节大小。
   * @param meta 表的元数据。
   * @return Null Bitmap 的字节数。
   */
  static int get_null_bitmap_size(const TableMeta &meta)
  {
    // 计算方式: ceil(总字段数 / 8.0)
    return (meta.field_num() + 7) / 8;
  }

  /**
   * @brief 检查记录中指定索引的字段是否为 NULL。
   * @param record 要检查的记录。
   * @param field_idx 要检查的字段的索引 (从0开始)。
   * @return 如果字段为 NULL，返回 true，否则返回 false。
   */
  static bool is_field_null(const Record &record, int field_idx)
  {
    // 注意: record.data() 指向 Null Bitmap 的起始位置
    common::Bitmap bitmap(const_cast<char *>(record.data()), record.len());
    return bitmap.get_bit(field_idx);
  }

  /**
   * @brief 将记录中指定索引的字段设置或取消设置为 NULL。
   * @param record 要修改的记录。
   * @param field_idx 要修改的字段的索引。
   * @param is_null true 表示设置为 NULL，false 表示取消设置。
   */
  static void set_field_null(Record &record, int field_idx, bool is_null)
  {
    // 注意: record.data() 指向 Null Bitmap 的起始位置
    common::Bitmap bitmap(record.data(), record.len());
    if (is_null) {
      bitmap.set_bit(field_idx);
    } else {
      bitmap.clear_bit(field_idx);
    }
  }

  /**
   * @brief 获取指向记录中指定字段数据区的指针。
   * @param record 记录对象。
   * @param field_meta 目标字段的元数据。
   * @return 指向该字段数据起始位置的指针。
   */
  static char *get_field_data(const Record &record, const FieldMeta &field_meta)
  {
    // 字段的偏移量(offset)已经包含了 Null Bitmap 的大小，
    // 因此可以直接用于从记录数据的起始位置计算。
    return const_cast<char *>(record.data()) + field_meta.offset();
  }
};