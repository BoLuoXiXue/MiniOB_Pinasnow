#include "sql/operator/update_physical_operator.h"
#include "sql/expr/tuple.h"
#include "storage/trx/trx.h"
#include "storage/record/record.h"
#include "common/log/log.h"
#include "common/sys/rc.h"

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

  if (children_.empty() || children_.front() == nullptr) {
    LOG_WARN("Update operator has no child");
    return RC::INTERNAL;
  }

  // 关键修复：告诉子算子，接下来的扫描是为了更新，需要获取写锁。
  // 这将通过我们新增的虚函数接口，将 READ_WRITE 模式设置到 IndexScanPhysicalOperator 中。
  LOG_ERROR("UPDATE_OP: Setting child operator mode to READ_WRITE.");
  children_.front()->set_read_write_mode(ReadWriteMode::READ_WRITE);
  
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
  if (children_.empty() || children_.front() == nullptr) {
    return RC::INTERNAL;
  }

  RC rc = RC::SUCCESS;
  // 循环直到子算子返回所有满足条件的行
  while (RC::SUCCESS == (rc = children_.front()->next())) {
    Tuple *old_tuple = children_.front()->current_tuple();
    if (nullptr == old_tuple) {
      LOG_WARN("Child operator returned success but tuple is null");
      return RC::INTERNAL;
    }
    
    // 从 Tuple 中获取底层的 Record
    // 这里假设子算子产生的是 RowTuple
    RowTuple *row_tuple = static_cast<RowTuple*>(old_tuple);
    Record &old_record = row_tuple->record();

    // 创建一个新 Record，并拷贝旧 Record 的数据
    Record new_record;
    rc = new_record.copy_data(old_record.data(), old_record.len());
    if (RC::SUCCESS != rc) {
      LOG_WARN("Failed to copy record data", "rc", strrc(rc));
      return rc;
    }

    // 在新 Record 的副本中修改指定字段的值
    rc = new_record.set_field(updated_field_->offset(), 
                              updated_field_->len(), 
                              new_value_.data(), 
                              new_value_.length());
                              
    if (RC::SUCCESS != rc) {
      LOG_WARN("Failed to set field in new record", "rc", strrc(rc));
      return rc;
    }
    
    // 调用事务接口执行更新
    rc = trx_->update_record(table_, old_record, new_record);
    if (RC::SUCCESS != rc) {
      LOG_WARN("Failed to update record in transaction", "rc", strrc(rc));
      return rc; // 如果更新失败，立即中止并返回错误
    }

    updated_rows_++;
  }

  if (rc == RC::NOTFOUND) {
    // 可以在这里设置最终结果，例如更新的行数
    // sql_result->set_affected_rows(updated_rows_);
    return RC::NOTFOUND;
  }

  // 如果是其他错误，则向上层传递
  return rc;
}