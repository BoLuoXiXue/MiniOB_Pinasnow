/* Copyright (c) 2021 Xie Meiyi(xiemeiyi@hust.edu.cn) and OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

//
// Created by Meiyi & Wangyunlai on 2021/5/12.
//

#pragma once

#include "storage/table/table_meta.h"
#include "storage/table/table_engine.h"
#include "storage/common/chunk.h"
#include "storage/record/lob_handler.h"
#include "common/types.h"
#include "common/lang/span.h"
#include "common/lang/functional.h"
#include "sql/stmt/update_stmt.h"
#include "storage/index/index_meta.h" // 包含 IndexType
#include <vector>

struct RID;
class Record;
class DiskBufferPool;
class RecordFileHandler;
class RecordScanner;
class ChunkFileScanner;
class ConditionFilter;
class DefaultConditionFilter;
class Index;
class IndexScanner;
class RecordDeleter;
class Trx;
class Db;

/**
 * @brief 表
 *
 */
class Table
{
public:
  Table() = default;
  ~Table();

  // TODO: use TableEngine replace Table
  friend class TableEngine;
  friend class HeapTableEngine;

  /**
   * 创建一个表
   * @param path 元数据保存的文件(完整路径)
   * @param name 表名
   * @param base_dir 表数据存放的路径
   * @param attribute_count 字段个数
   * @param attributes 字段
   */
  RC create(Db *db, int32_t table_id, const char *path, const char *name, const char *base_dir,
      span<const AttrInfoSqlNode> attributes, const vector<string> &primary_keys, StorageFormat storage_format,
      StorageEngine storage_engine);

  /**
   * 打开一个表，将其元数据和数据文件打开并将元数据加载到内存中，还包括打开索引文件
   * @param meta_file 保存表元数据的文件完整路径
   * @param base_dir 表所在的文件夹，表记录数据文件、索引数据文件存放位置
   */
  RC open(Db *db, const char *meta_file, const char *base_dir);

  RC rename(const string &new_name);

  /**
   * @brief 删除与此表相关的所有物理文件（元数据、数据、索引等）
   */
  RC drop_physical_files();

  /**
   * @brief 根据给定的字段生成一个记录/行
   * @details 通常是由用户传过来的字段，按照schema信息组装成一个record。
   * @param value_num 字段的个数
   * @param values    每个字段的值
   * @param record    生成的记录数据
   */
  RC make_record(int value_num, const Value *values, Record &record);

  /**
   * @brief 基于旧记录，生成一个包含更新后数据的新记录
   * @param old_record 原始记录 (用于复制)
   * @param fields     包含新 Value 的字段列表
   * @param new_record [out] 生成的新记录
   */
  RC build_updated_record(const Record &old_record,
                          const std::vector<std::pair<const FieldMeta*, Value>> &field_values,
                            Record &new_record);

  /**
   * @brief 设置记录中某个字段的值，功能和 set_filed 函数相同，只是用了 set_value_to_record 来将值写入记录并处理 LOB 字段
   * @param record 要修改的记录
   * @param field 字段元数据
   * @param value 新值
   */
  RC set_field_value_to_record(Record &record, const FieldMeta *field, const Value &value);

  /**
   * @brief 在当前的表中插入一条记录
   * @details 在表文件和索引中插入关联数据。这里只管在表中插入数据，不关心事务相关操作。
   * @param record[in/out] 传入的数据包含具体的数据，插入成功会通过此字段返回RID
   */
  RC insert_record(Record &record);

  RC insert_chunk(const Chunk &chunk);
  RC delete_record(const Record &record);
  RC update_record(const Record &old_record, Record &new_record, Trx *trx);
  RC insert_record_with_trx(Record &record, Trx *trx);
  RC delete_record_with_trx(const Record &record, Trx *trx);
  RC update_record_with_trx(const Record &old_record, const Record &new_record, Trx *trx);
  RC get_record(const RID &rid, Record &record);

  // TODO refactor
  // RC create_index(Trx *trx, const std::vector<const FieldMeta *> &field_metas, const char *index_name, bool is_unique = false);

RC create_index(Trx *trx, const std::vector<const FieldMeta *> &field_metas, 
                const char *index_name, bool is_unique,
                IndexMeta::IndexType index_type, const char *parser_name);

  RC drop_index(Trx *trx,const char *index_name);//已经匹配对应表，所以只需要考虑索引名

  RC get_record_scanner(RecordScanner *&scanner, Trx *trx, ReadWriteMode mode);

  RC get_chunk_scanner(ChunkFileScanner &scanner, Trx *trx, ReadWriteMode mode);

  /**
   * @brief 可以在页面锁保护的情况下访问记录
   * @details 当前是在事务中访问记录，为了提供一个"原子性"的访问模式
   * @param rid
   * @param visitor
   * @return RC
   */
  RC visit_record(const RID &rid, function<bool(Record &)> visitor);

  /**
   * @brief 检查指定的字段列表是否可以插入
   * @param field_names 要插入的字段名列表
   * @return RC::SUCCESS 表示可以插入，否则返回错误码
   */
  RC check_insert_fields(const vector<string> &field_names) const;

  TableEngine* engine() const { return engine_.get(); }

public:
  int32_t     table_id() const { return table_meta_.table_id(); }
  const char *name() const;

  Db *db() const { return db_; }

  const TableMeta &table_meta() const;

  LobFileHandler *lob_handler() const { return lob_handler_; }

  RC sync();

private:
  RC set_value_to_record(char *record_data, const Value &value, const FieldMeta *field);

private:
  // RC init_record_handler(const char *base_dir);

public:
  Index *find_index(const char *index_name) const;
  Index *find_index_by_field(const char *field_name) const;

private:
  Db       *db_ = nullptr;
  TableMeta table_meta_;
  // DiskBufferPool    *data_buffer_pool_ = nullptr;  /// 数据文件关联的buffer pool
  // RecordFileHandler *record_handler_   = nullptr;  /// 记录操作
  // vector<Index *>    indexes_;
  // 利用“表引擎”的抽象将表的逻辑概念与物理操作解耦，将底层的记录和索引管理交给表引擎去实现
  unique_ptr<TableEngine> engine_      = nullptr;
  LobFileHandler         *lob_handler_ = nullptr;
};
