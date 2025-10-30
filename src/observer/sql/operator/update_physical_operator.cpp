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

RC UpdatePhysicalOperator::open(Trx *trx)
{
  if (nullptr == trx) {
    return RC::INVALID_ARGUMENT;
  }
  trx_ = trx;
  updated_rows_ = 0;
  executed_ = false; // 初始化执行状态
  target_rids_.clear(); // 确保RID列表是空的

  if (children_.empty() || children_.front() == nullptr) {
    LOG_WARN("Update operator has no child");
    return RC::INTERNAL;
  }

  return children_.front()->open(trx);
}

RC UpdatePhysicalOperator::close()
{
  LOG_INFO("Update completed", "updated_rows", updated_rows_);
  return RC::SUCCESS;
}

RC UpdatePhysicalOperator::next()
{
  // 如果批处理已经执行过，直接返回结束信号
  if (executed_) {
    return RC::RECORD_EOF;
  }
  
  // 标记为已执行，确保此函数体内的逻辑只运行一次
  executed_ = true;

  // ---------- 阶段一：物化 (Materialization) ----------
  RC rc = RC::SUCCESS;
  while (RC::SUCCESS == (rc = children_.front()->next())) {
    Tuple *tuple = children_.front()->current_tuple();
    if (nullptr == tuple) {
      LOG_WARN("Child operator returned success but tuple is null");
      children_.front()->close(); // 确保在出错时也关闭
      return RC::INTERNAL;
    }
    
    RowTuple *row_tuple = static_cast<RowTuple*>(tuple);
    target_rids_.push_back(row_tuple->record().rid());
  }
  
  // 检查扫描是否正常结束
  if (rc != RC::RECORD_EOF) {
    LOG_WARN("Failed during record scanning phase", "rc", strrc(rc));
    children_.front()->close(); // 确保在出错时也关闭
    return rc;
  }
  
  // 在这里关闭子算子以释放锁
  rc = children_.front()->close();
  if (rc != RC::SUCCESS) {
    LOG_WARN("Failed to close child scanner, resources may be leaked", "rc", strrc(rc));
    return rc;
  }

  // ---------- 阶段二：执行 (Execution) ----------
  for (const auto& rid : target_rids_) {
    Record old_record;
    
    rc = table_->get_record(rid, old_record);
    if (RC::SUCCESS != rc) {
      LOG_ERROR("Failed to get record for update", "rid", rid.to_string().c_str(), "rc", strrc(rc));
      return rc; 
    }

    Record new_record;
    rc = new_record.copy_data(old_record.data(), old_record.len());
    if (RC::SUCCESS != rc) {
        LOG_WARN("Failed to copy record data", "rc", strrc(rc));
        return rc;
    }

    // 处理所有待更新的字段
    for (const auto& field_info : update_fields_) {
      const FieldMeta *field = field_info.field;
      const Value &value = field_info.value;

      if (field->type() == AttrType::TEXTS) {
        LobFileHandler *lob_handler = table_->lob_handler();
        if (lob_handler == nullptr) {
          LOG_WARN("LOB handler is not initialized when updating text field", "table", table_->name());
          return RC::INTERNAL;
        }

        std::string text_data = value.get_string();
        if (text_data.size() > TEXT_MAX_LENGTH) {
          LOG_WARN("text data exceeds maximum length", "table", table_->name(), "field", field->name(),
              "length", text_data.size());
          return RC::INVALID_ARGUMENT;
        }

        LobRef new_lob_ref = make_lob_ref(-1, 0);
        if (!text_data.empty()) {
          int64_t offset = 0;
          rc = lob_handler->insert_data(offset, static_cast<int64_t>(text_data.size()), text_data.data());
          if (rc != RC::SUCCESS) {
            LOG_WARN("failed to insert lob data for text update", "table", table_->name(),
                "field", field->name(), "rc", strrc(rc));
            return rc;
          }
          new_lob_ref = make_lob_ref(offset, static_cast<uint32_t>(text_data.size()));
        }

        if (field->len() < static_cast<int>(sizeof(LobRef))) {
          LOG_ERROR("field length is smaller than lob reference size", "field", field->name(),
              "field_len", field->len(), "lob_ref_size", sizeof(LobRef));
          return RC::INTERNAL;
        }

        char *field_slot = new_record.data() + field->offset();
        memset(field_slot, 0, field->len());
        memcpy(field_slot, &new_lob_ref, sizeof(LobRef));
      } else {
        rc = new_record.set_field(field->offset(),
            field->len(),
            value.data(),
            value.length());

        if (RC::SUCCESS != rc) {
          LOG_WARN("Failed to set field in new record", "rc", strrc(rc));
          return rc;
        }
      }
    }
    
    rc = trx_->update_record(table_, old_record, new_record);
    if (RC::SUCCESS != rc) {
      LOG_WARN("Failed to update a record in transaction", "rid", rid.to_string().c_str(), "rc", strrc(rc));
      return rc;
    }
    
    updated_rows_++;
  }

  return RC::RECORD_EOF;
}