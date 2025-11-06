#pragma once

#include "common/sys/rc.h"

class SQLStageEvent;

class DropViewExecutor
{
public:
  DropViewExecutor()          = default;
  virtual ~DropViewExecutor() = default;

  RC execute(SQLStageEvent *sql_event);
};
