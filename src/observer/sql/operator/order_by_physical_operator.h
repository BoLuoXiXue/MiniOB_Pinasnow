#pragma once

#include "sql/operator/physical_operator.h"
#include "sql/parser/parse_defs.h"
#include "sql/expr/tuple.h"
#include <fstream>

/**
 * @brief ORDER BY 物理算子 - 使用外部排序
 * @ingroup PhysicalOperator
 */
class OrderByPhysicalOperator : public PhysicalOperator
{
public:
  // 内存限制的 tuple 数量，默认为 8192 个，不超过 8MB
  OrderByPhysicalOperator(vector<OrderByNode> &&order_by_nodes, size_t memory_limit_tuples = 8192);
  virtual ~OrderByPhysicalOperator();

  PhysicalOperatorType type() const override { return PhysicalOperatorType::ORDER_BY; }
  OpType               get_op_type() const override { return OpType::ORDERBY; }

  RC open(Trx *trx) override;
  RC open(Trx *trx, Tuple *outer_tuple) override;
  RC next() override;
  RC close() override;

  Tuple *current_tuple() override;

private:
  /**
   * @brief 比较两个 tuple 的大小
   */
  bool compare_tuples(const ValueListTuple &left, const ValueListTuple &right) const;

  /**
   * @brief Phase 1: 生成排序好的临时文件(runs)
   */
  RC generate_sorted_runs(Trx *trx);

  /**
   * @brief Phase 2: 多路归并所有 runs
   */
  RC merge_sorted_runs();

  /**
   * @brief 将 ValueListTuple 序列化到文件
   */
  RC write_tuple_to_file(int fd, const ValueListTuple &tuple);

  /**
   * @brief 从文件反序列化 ValueListTuple
   */
  RC read_tuple_from_file(int fd, ValueListTuple &tuple);

  /**
   * @brief 清理临时文件
   */
  void cleanup_temp_files();

  /**
   * @brief 生成临时文件名
   */
  string generate_temp_filename(int run_id);

private:
  struct MergeContext
  {
    int            fd;             ///< 文件描述符
    ValueListTuple current_tuple;  ///< 当前读取的 tuple
    bool           has_data;       ///< 是否还有数据
    int            run_id;         ///< run 文件编号
  };

  vector<OrderByNode> order_by_nodes_;       ///< ORDER BY 排序规则
  size_t              memory_limit_tuples_;  ///< 内存中最多保存的 tuple 数量

  vector<string>       temp_files_;            ///< 临时文件列表
  vector<MergeContext> merge_contexts_;        ///< 归并上下文
  ValueListTuple       current_result_tuple_;  ///< 当前归并结果
  bool                 merge_finished_;        ///< 归并是否完成

  string temp_dir_;  ///< 临时文件目录
};