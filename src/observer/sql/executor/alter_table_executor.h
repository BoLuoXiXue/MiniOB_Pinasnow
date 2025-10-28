#pragma once

#include "common/sys/rc.h"

class SQLStageEvent;

/**
 * @brief 修改表的执行器
 * @ingroup Executor
 */
class AlterTableExecutor
{
public:
  AlterTableExecutor()          = default;
  virtual ~AlterTableExecutor() = default;

  RC execute(SQLStageEvent *sql_event);
};