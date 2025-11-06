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

// 旧构造函数：单字段更新
UpdatePhysicalOperator::UpdatePhysicalOperator(Table *table, const FieldMeta *field, unique_ptr<Expression> value)
    : table_(table)
{
  UpdateFieldInfo info;
  info.field = field;
  info.value = std::move(value);
  update_fields_.push_back(std::move(info));
}

// 新构造函数：多字段更新
UpdatePhysicalOperator::UpdatePhysicalOperator(Table *table, std::vector<UpdateFieldInfo> &&fields)
    : table_(table), update_fields_(std::move(fields))
{}

RC UpdatePhysicalOperator::close()
{
  LOG_INFO("Update completed", "updated_rows", updated_rows_);
  return RC::SUCCESS;
}

RC UpdatePhysicalOperator::open(Trx *trx)
{
    // 没有子算子，意味着条件恒假，直接返回成功
    if(children_.empty() || children_.front() == nullptr) {
        return RC::SUCCESS;
    }

    // if (nullptr == trx) {
    //     return RC::INVALID_ARGUMENT;
    // }
    trx_ = trx;
    updated_rows_ = 0;
    
    // ------------------ 升级为三阶段执行模型 ------------------
    
    // 阶段一：物化 (Materialization) - 保持不变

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
        
        // 从 tuple 中递归查找对应表的 RowTuple
        RowTuple *row_tuple = Tuple::find_row_tuple(tuple, table_);
        if (nullptr == row_tuple) {
            LOG_WARN("Failed to find RowTuple for table %s in the tuple structure", table_->name());
            children_.front()->close();
            return RC::INTERNAL;
        }
        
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

                // 创建 RowTuple 用于表达式求值
                RowTuple row_tuple;
                row_tuple.set_record(&old_record);
                row_tuple.set_schema(table_, table_->table_meta().field_metas());

                Record new_record;
                rc = new_record.copy_data(old_record.data(), old_record.len());
                if (rc != RC::SUCCESS) return rc;
                
                // 构建新记录：对每个字段的表达式求值
                for (const auto& field_info : update_fields_) {
                    // 对表达式求值
                    Value new_value;
                    rc = field_info.value->get_value(row_tuple, new_value);
                    if (rc != RC::SUCCESS) {
                        LOG_WARN("Failed to evaluate expression for field", "field", field_info.field->name(), "rc", strrc(rc));
                        return rc;
                    }

                    // 设置字段值
                    rc = table_->set_field_value_to_record(new_record, field_info.field, new_value);
                    if (RC::SUCCESS != rc) {
                      LOG_WARN("Failed to set field in new record", "rc", strrc(rc));
                      return rc;
                    }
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
        // 1. 获取原始记录 (包含旧 LobRef)
        rc = table_->get_record(rid, old_record);
        if (rc != RC::SUCCESS) {
             LOG_ERROR("Update failed: could not read old record.", "rid", rid.to_string().c_str(), "rc", strrc(rc));
             return rc;
        }

        // 2. 创建 RowTuple 用于表达式求值
        RowTuple row_tuple;
        row_tuple.set_record(&old_record);
        row_tuple.set_schema(table_, table_->table_meta().field_metas());

        // 3. 准备更新字段的 Value 列表
        std::vector<std::pair<const FieldMeta*, Value>> field_values;
        for (const auto& field_info : update_fields_) {
            Value new_value;
            rc = field_info.value->get_value(row_tuple, new_value);
            if (rc != RC::SUCCESS) {
                LOG_ERROR("Failed to evaluate expression for field", "field", field_info.field->name(), "rc", strrc(rc));
                return rc;
            }
            field_values.emplace_back(field_info.field, new_value);
        }

        // 4. 构建新记录
        // 该函数内部通过调用 set_value_to_record 来处理 LOB 字段
        Record new_record;
        rc = table_->build_updated_record(old_record, field_values, new_record);
        if (rc != RC::SUCCESS) {
             LOG_ERROR("Update failed: could not build updated record.", "rid", rid.to_string().c_str(), "rc", strrc(rc));
             return rc;
        }

        // 5. 执行更新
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