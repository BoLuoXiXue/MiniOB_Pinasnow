#pragma once

#include "sql/operator/physical_operator.h"
#include "storage/table/table.h"
#include "storage/field/field_meta.h"
#include "common/value.h"
#include "common/lang/vector.h"
#include "sql/stmt/update_stmt.h"

/**
 * @brief 物理更新算子
 * @details 执行更新操作的物理算子
 */
class UpdatePhysicalOperator : public PhysicalOperator
{
public:
  // 旧构造函数：单字段更新（保留向后兼容）
  UpdatePhysicalOperator(Table *table, const FieldMeta *field, unique_ptr<Expression> value);
  
  // 新构造函数：多字段更新（深拷贝）
  UpdatePhysicalOperator(Table *table, std::vector<UpdateFieldInfo> &&fields);
  
  ~UpdatePhysicalOperator() = default;

  PhysicalOperatorType type() const override { return PhysicalOperatorType::UPDATE; }
  string name() const override { return "UPDATE"; }

  RC open(Trx *trx) override;
  RC next() override;
  RC close() override;

private:
  Table *table_;
  std::vector<UpdateFieldInfo> update_fields_;  ///< 更新的字段列表
  Trx *trx_ = nullptr;
  int updated_rows_ = 0;
  std::vector<RID> target_rids_; ///< 用于物化所有待更新记录的RID
  bool executed_ = false;       ///< 确保批处理逻辑只执行一次
};