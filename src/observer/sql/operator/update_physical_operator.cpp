#include "sql/operator/update_physical_operator.h"
#include "sql/expr/tuple.h"
#include "storage/trx/trx.h"
#include "storage/record/record.h"
#include "common/log/log.h"
#include "common/sys/rc.h"
#include "common/lang/vector.h"

UpdatePhysicalOperator::UpdatePhysicalOperator(Table *table, const FieldMeta *field, Value value)
    : table_(table),
      updated_field_(field),
      new_value_(std::move(value))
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

  // 【重要变更】：移除 set_read_write_mode 调用。
  // 在新模式下，第一阶段的扫描是纯只读操作，用于收集RID。
  // 我们不再需要提前请求写锁。
  
  return children_.front()->open(trx);
}

RC UpdatePhysicalOperator::close()
{
  if (children_.empty() || children_.front() == nullptr) {
    return RC::INTERNAL;
  }
  LOG_INFO("Update completed", "updated_rows", updated_rows_);
  return children_.front()->close();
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
  
  // --- 新增代码：在这里关闭子算子以释放锁 ---
  rc = children_.front()->close();
  if (rc != RC::SUCCESS) {
    LOG_WARN("Failed to close child scanner, resources may be leaked", "rc", strrc(rc));
    return rc;
  }
  // --- 新增代码结束 ---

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

    rc = new_record.set_field(updated_field_->offset(), 
                              updated_field_->len(), 
                              new_value_.data(), 
                              new_value_.length());
                              
    if (RC::SUCCESS != rc) {
      LOG_WARN("Failed to set field in new record", "rc", strrc(rc));
      return rc;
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