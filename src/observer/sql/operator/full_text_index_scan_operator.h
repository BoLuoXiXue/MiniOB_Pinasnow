#pragma once

#include "sql/operator/physical_operator.h"
#include "sql/expr/tuple.h"
#include "storage/record/record_manager.h"
#include "storage/record/record_scanner.h"
#include "storage/index/full_text_index.h"
#include "sql/expr/expr_match_against.h"
#include <map>
#include <vector>

class Table;

/**
 * @brief 全文索引扫描物理算子
 * @ingroup PhysicalOperator
 */
class FullTextIndexScanOperator : public PhysicalOperator
{
public:
  FullTextIndexScanOperator(Table *table, FullTextIndex *index, ReadWriteMode mode,
                            unique_ptr<ExprMatchAgainst> match_expr);

  virtual ~FullTextIndexScanOperator() = default;

  PhysicalOperatorType type() const override { return PhysicalOperatorType::FULLTEXT_SCAN; }
  string param() const override;

  RC open(Trx *trx) override;
  RC open(Trx *trx, Tuple *outer_tuple) override;
  RC next() override;
  RC close() override;

  Tuple *current_tuple() override;

  void set_predicates(vector<unique_ptr<Expression>> &&exprs);

private:
  RC filter(Tuple &tuple, bool &result);
  RC calculate_bm25_scores();

private:
  Trx          *trx_   = nullptr;
  Table        *table_ = nullptr;
  FullTextIndex *index_ = nullptr;
  ReadWriteMode  mode_  = ReadWriteMode::READ_WRITE;

  unique_ptr<ExprMatchAgainst> match_expr_; // MATCH 表达式
  vector<unique_ptr<Expression>> predicates_; // 剩余的谓词

  Record   current_record_;
  FullTextScanTuple tuple_; // 使用我们自定义的 Tuple

  // 预先计算的 (RID, score) 列表
  std::vector<std::pair<RID, Value>> scored_rids_;
  size_t                             result_iterator_ = 0;
};