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
// Created by Wangyunlai on 2023/4/24.
//

#include "storage/trx/vacuous_trx.h"
#include <cstring> // 需要包含 cstring 以使用 memcmp

RC VacuousTrxKit::init() { return RC::SUCCESS; }

const vector<FieldMeta> *VacuousTrxKit::trx_fields() const { return nullptr; }

Trx *VacuousTrxKit::create_trx(LogHandler &) { return new VacuousTrx; }

Trx *VacuousTrxKit::create_trx(LogHandler &, int32_t /*trx_id*/) { return nullptr; }

void VacuousTrxKit::destroy_trx(Trx *trx) { delete trx; }

void VacuousTrxKit::all_trxes(vector<Trx *> &trxes) { return; }

LogReplayer *VacuousTrxKit::create_log_replayer(Db &, LogHandler &) { return new VacuousTrxLogReplayer; }

////////////////////////////////////////////////////////////////////////////////

RC VacuousTrx::insert_record(Table *table, Record &record) { return table->insert_record(record); }

RC VacuousTrx::delete_record(Table *table, Record &record) { return table->delete_record(record); }

// RC VacuousTrx::update_record(Table *table, Record &old_record, Record &new_record)
// {
//     // VacuousTrx 不关心事务，直接调用表的物理删除和插入方法
//     // 这种实现方式与该文件中已有的 insert_record 和 delete_record 方法保持一致
//     RC rc = table->delete_record(old_record);
//     if (rc != RC::SUCCESS) {
//         return rc;
//     }
//     return table->insert_record(new_record);
// }

// VacuousTrx::update_record 的新实现
RC VacuousTrx::update_record(Table *table, Record &old_record, Record &new_record)
{
    const TableMeta &meta = table->table_meta();
    bool indexed_col_updated = false;

    // 1. 检查是否有任何索引列的值发生了变化
    for (int i = 0; i < meta.index_num(); ++i) {
        const IndexMeta *index_meta = meta.index(i);
        const FieldMeta *field = meta.field(index_meta->field());

        if (field != nullptr) {
            // 使用 memcmp 比较旧记录和新记录中该字段的内存内容
            if (std::memcmp(old_record.data() + field->offset(), 
                            new_record.data() + field->offset(), 
                            field->len()) != 0)
            {
                indexed_col_updated = true;
                break; // 只要有一个索引列被修改，就必须走“删除+插入”
            }
        }
    }

    // [可选但推荐] 2. 检查记录长度是否变化 (为了未来支持变长字段)
    if (old_record.len() != new_record.len()) {
        indexed_col_updated = true;
    }

    // 3. 根据检查结果选择执行路径
    if (indexed_col_updated) {
        // --- 慢速路径：删除 + 插入 (处理索引列更新或变长) ---
        LOG_TRACE("Performing delete+insert update for indexed column.");
        RC rc = table->delete_record(old_record);
        if (rc != RC::SUCCESS) {
            return rc;
        }
        return table->insert_record(new_record);
    } else {
        // --- 快速路径：原地更新 ---
        LOG_TRACE("Performing in-place update for non-indexed column.");
        // 将旧记录的 RID 赋给新记录，因为物理位置不变
        new_record.set_rid(old_record.rid()); 
        return table->update_record_inplace(new_record);
    }
}

RC VacuousTrx::visit_record(Table *table, Record &record, ReadWriteMode) { return RC::SUCCESS; }

RC VacuousTrx::start_if_need() { return RC::SUCCESS; }

RC VacuousTrx::commit() { return RC::SUCCESS; }

RC VacuousTrx::rollback() { return RC::SUCCESS; }

RC VacuousTrx::redo(Db *, const LogEntry &) { return RC::SUCCESS; }
