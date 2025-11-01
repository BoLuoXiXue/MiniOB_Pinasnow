#include "sql/operator/update_physical_operator.h"
#include "sql/expr/tuple.h"
#include "storage/trx/trx.h"
#include "storage/record/record.h"
#include "common/log/log.h"
#include "common/sys/rc.h"
#include "common/lang/vector.h"
#include "common/type/lob_ref.h"

#include <cstring>
#include <string>

#include "storage/table/table.h"
#include "storage/table/table_engine.h"
#include "storage/index/index.h"
#include "storage/index/bplus_tree_index.h"
#include <set>
#include "storage/record/lob_handler.h"

// 旧构造函数：单字段更新（向后兼容）
UpdatePhysicalOperator::UpdatePhysicalOperator(Table *table, const FieldMeta *field, Value value)
    : table_(table)
{
  UpdateFieldInfo info;
  info.field = field;
  info.value = std::move(value);
  update_fields_.push_back(std::move(info));
}

// 新构造函数：多字段更新
UpdatePhysicalOperator::UpdatePhysicalOperator(Table *table, std::vector<UpdateFieldInfo> fields)
    : table_(table), update_fields_(std::move(fields))
{}

RC UpdatePhysicalOperator::close()
{
  LOG_INFO("Update completed", "updated_rows", updated_rows_);
  return RC::SUCCESS;
}

RC UpdatePhysicalOperator::open(Trx *trx)
{
    if (nullptr == trx) {
        return RC::INVALID_ARGUMENT;
    }
    trx_ = trx;
    updated_rows_ = 0;
    
    // ------------------ 升级为三阶段执行模型 ------------------
    
    // 阶段一：物化 (Materialization) - 保持不变
    if (children_.empty() || children_.front() == nullptr) {
        LOG_WARN("Update operator has no child");
        return RC::INTERNAL;
    }

    RC rc = children_.front()->open(trx);
    if (rc != RC::SUCCESS) {
        LOG_WARN("Failed to open child scanner for update", "rc", strrc(rc));
        return rc;
    }

    std::vector<RID> target_rids_;
    while (RC::SUCCESS == (rc = children_.front()->next())) {
        Tuple *tuple = children_.front()->current_tuple();
        if (nullptr == tuple) {
            LOG_WARN("Child operator returned success but tuple is null");
            children_.front()->close();
            return RC::INTERNAL;
        }
        RowTuple *row_tuple = static_cast<RowTuple*>(tuple);
        target_rids_.push_back(row_tuple->record().rid());
    }

    if (rc != RC::RECORD_EOF) {
        LOG_WARN("Failed during record scanning phase", "rc", strrc(rc));
        children_.front()->close();
        return rc;
    }

    rc = children_.front()->close();
    if (rc != RC::SUCCESS) {
        LOG_WARN("Failed to close child scanner, resources may be leaked", "rc", strrc(rc));
        return rc;
    }

    // ==================== 阶段二：验证 (Validation) - 新增逻辑 ====================
    // 在实际执行任何更新之前，检查整个操作是否会违反唯一性约束。
    for (Index *index : table_->engine()->get_indexes()) {
        if (index->index_meta().is_unique()) {
            std::set<std::string> new_keys; // 用于检查在本次UPDATE内部是否会产生重复

            for (const auto& rid : target_rids_) {
                Record old_record;
                rc = table_->get_record(rid, old_record);
                if (rc != RC::SUCCESS) return rc;

                Record new_record;
                rc = new_record.copy_data(old_record.data(), old_record.len());
                if (rc != RC::SUCCESS) return rc;
                
                // 构建新记录
                for (const auto& field_info : update_fields_) {
                    new_record.set_field(field_info.field->offset(), field_info.field->len(), field_info.value.data(), field_info.value.length());
                }

                // 检查新记录是否会与数据库中已存在的、且不是我们正在更新的其他记录冲突
                rc = index->check_unique_conflict(new_record, old_record);
                if (rc != RC::SUCCESS) {
                    // 如果与数据库中已存在的其他记录冲突，则直接失败
                    LOG_WARN("Update violates unique constraint with existing rows.", "rc", strrc(rc));
                    return rc;
                }

                // 从新记录中构建索引键，并检查在本次UPDATE操作内部是否会导致冲突
                std::vector<char> key_buffer;
                static_cast<BplusTreeIndex*>(index)->build_key_buffer(new_record.data(), key_buffer);
                std::string key_str(key_buffer.begin(), key_buffer.end());

                if (new_keys.count(key_str)) {
                    // 如果这个新键在本次UPDATE中已经被用过了，说明该操作本身会产生重复
                    LOG_WARN("Update operation attempts to create duplicate keys within the same statement.");
                    return RC::RECORD_DUPLICATE_KEY;
                }
                new_keys.insert(key_str);
            }
        }
    }
    // ==================== 验证阶段结束 ====================

    // 阶段三：执行 (Execution) - 只有在验证通过后才执行
    for (const auto& rid : target_rids_) {
        Record old_record;
        // get_record ->
        // 返回包含原始 LobRef 的副本，这正是我们需要的。
        rc = table_->get_record(rid, old_record);
        if (rc != RC::SUCCESS) {
             LOG_ERROR("Update failed: could not read old record.", "rid", rid.to_string().c_str(), "rc", strrc(rc));
             return rc;
        }

        Record new_record;
        new_record.copy_data(old_record.data(), old_record.len());
        new_record.set_rid(rid); 

        // ------------------- [BEGIN 兼容性修复 缺陷 2] -------------------
        // 缺陷: `new_record.set_field` 
        //       对 TEXTS 类型是错误的。
        // 修复: 模仿 `table.cpp` 的 LOB-aware 逻辑，
        //       并为所有其他类型保留原有逻辑。

        // [修复] 将 lob_handler 的获取移动到循环内部，
        // 并且只在需要时 (即更新 TEXT 时) 才获取。
        LobFileHandler *lob_handler = nullptr; 

        for (const auto& field_info : update_fields_) {
            const FieldMeta* field = field_info.field;
            const Value& value = field_info.value;

            if (field->type() == AttrType::TEXTS) {
                // [新逻辑]: 仅用于 TEXTS
                
                // [修复] 在第一次需要时才获取 LOB 处理器
                if (lob_handler == nullptr) {
                    lob_handler = table_->lob_handler();
                    if (lob_handler == nullptr) {
                        LOG_WARN("LOB handler is missing during TEXT update");
                        return RC::INTERNAL;
                    }
                }

                // 1. 获取要写入的 LOB 数据
                string text_data = value.get_string(); 
                if (text_data.size() > TEXT_MAX_LENGTH) {
                    LOG_WARN("text data exceeds max length");
                    return RC::INVALID_ARGUMENT;
                }

                // 2. 将新数据写入 LOB 文件
                int64_t new_offset = -1;
                uint32_t new_length = 0;
                
                if (!text_data.empty()) {
                    new_length = static_cast<uint32_t>(text_data.size());
                    rc = lob_handler->insert_data(new_offset, new_length, text_data.data());
                    if (rc != RC::SUCCESS) {
                        LOG_WARN("failed to insert new LOB data", "rc", strrc(rc));
                        return rc;
                    }
                }

                // 3. 创建新的 LobRef
                LobRef new_lob_ref = make_lob_ref(new_offset, new_length);

                // 4. 将 *新 LobRef* (16字节) 写入 new_record 缓冲区
                if (field->offset() + static_cast<int>(LOB_REF_SIZE) > new_record.len()) {
                    LOG_ERROR("LOB ref overflows record buffer");
                    return RC::INTERNAL;
                }
                memcpy(new_record.data() + field->offset(), &new_lob_ref, LOB_REF_SIZE);

            } else {
                // [保留的原有逻辑]: 你的所有其他数据类型 (int, char, float...) 
                // 将 100% 执行此处的原有 set_field 逻辑。
                rc = new_record.set_field(field->offset(), field->len(), value.data(), value.length());
                if (rc != RC::SUCCESS) {
                    LOG_WARN("Failed to set non-LOB field during update", "rc", strrc(rc));
                    return rc;
                }
            }
        }
        // -------------------- [END 修复 缺陷 2] --------------------
        
        // 此时的 'new_record' 包含了正确的新 LobRef (用于 LOB 字段)
        // 'old_record' 包含了旧的 LobRef。
        
        // 调用事务层 -> table -> engine
        rc = trx_->update_record(table_, old_record, new_record);
        if (rc != RC::SUCCESS) {
            // 如果这里仍然失败，说明可能存在并发问题或其他未预料的错误
            LOG_ERROR("Update failed during execution phase after successful validation.", "rc", strrc(rc));
            return rc;
        }
        updated_rows_++;
    }

    return RC::SUCCESS;
}

RC UpdatePhysicalOperator::next()
{
    // 遵循InsertPhysicalOperator的模式，所有工作已在open()中完成。
    return RC::RECORD_EOF;
}