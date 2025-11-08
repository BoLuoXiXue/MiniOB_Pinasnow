#include "sql/expr/expr_match_against.h"
#include "sql/expr/tuple.h"
#include "sql/expr/tuple_cell.h"

RC ExprMatchAgainst::get_value(const Tuple &tuple, Value &value) const
{
    // FullTextIndexScanOperator (我们稍后创建) 会计算分数，
    // 并将其放入一个别名为 FTS_SCORE_ALIAS_NAME ("score") 的单元格中。
    // 此函数仅负责按别名从元组中提取该值。
    
    // 我们使用 TupleCellSpec 按别名查找
    TupleCellSpec score_spec(FTS_SCORE_ALIAS_NAME);
    
    RC rc = tuple.find_cell(score_spec, value);
    if (rc == RC::NOTFOUND) {
        LOG_WARN("Failed to find 'score' column in tuple. Is MATCH...AGAINST used in WHERE clause?",
                 "alias", FTS_SCORE_ALIAS_NAME);
        // 如果找不到，可能是在没有 FTS 算子的上下文中使用，返回 0.0
        value.set_float(0.0f);
        return RC::SUCCESS;
    }
    return rc;
}

RC ExprMatchAgainst::try_get_value(Value &value) const
{
    // MATCH...AGAINST 表达式的值依赖于行数据，不能静态求值。
    return RC::UNIMPLEMENTED;
}