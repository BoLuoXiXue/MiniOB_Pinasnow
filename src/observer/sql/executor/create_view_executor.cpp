/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

//
// Created for view support
//

#include "sql/executor/create_view_executor.h"
#include "event/sql_event.h"
#include "event/session_event.h"
#include "session/session.h"
#include "sql/stmt/create_view_stmt.h"
#include "sql/stmt/select_stmt.h"
#include "storage/db/db.h"
#include "storage/view/view.h"
#include "sql/optimizer/logical_plan_generator.h"
#include "sql/optimizer/physical_plan_generator.h"
#include "sql/optimizer/rewriter.h"
#include "common/log/log.h"

RC CreateViewExecutor::execute(SQLStageEvent *sql_event)
{
  Stmt *stmt = sql_event->stmt();
  ASSERT(stmt->type() == StmtType::CREATE_VIEW, "invalid statement type");

  CreateViewStmt *create_view_stmt = static_cast<CreateViewStmt *>(stmt);
  SessionEvent   *session_event    = sql_event->session_event();
  Session        *session          = session_event->session();
  Db             *db               = session->get_current_db();

  // 1. 创建视图对应的 SelectStmt
  SelectSqlNode *select_sql = create_view_stmt->select_sql();
  Stmt          *select_stmt_base = nullptr;
  RC rc = SelectStmt::create(db, *select_sql, select_stmt_base);
  if (OB_FAIL(rc)) {
    LOG_WARN("Failed to create select stmt for view: %s, rc=%s", 
             create_view_stmt->view_name().c_str(), strrc(rc));
    return rc;
  }

  SelectStmt *select_stmt = static_cast<SelectStmt *>(select_stmt_base);

  // 2. 创建视图并传入 SelectStmt
  rc = db->create_view(create_view_stmt->view_name().c_str(), create_view_stmt->column_names(), *select_stmt);
  if (OB_FAIL(rc)) {
    LOG_WARN("Failed to create view: %s, rc=%s", create_view_stmt->view_name().c_str(), strrc(rc));
    delete select_stmt_base;
    return rc;
  }

  // 3. 创建逻辑算子
  unique_ptr<LogicalOperator> logical_oper;
  LogicalPlanGenerator logical_generator;
  rc = logical_generator.create(select_stmt_base, logical_oper);
  if (OB_FAIL(rc)) {
    LOG_WARN("Failed to create logical operator for view: %s, rc=%s",
             create_view_stmt->view_name().c_str(), strrc(rc));
    delete select_stmt_base;
    return rc;
  }

  // 4. 使用 Rewriter 优化逻辑算子
  Rewriter rewriter;
  bool change_made = false;
  do {
    change_made = false;
    rc = rewriter.rewrite(logical_oper, change_made);
    if (OB_FAIL(rc)) {
      LOG_WARN("Failed to rewrite logical operator for view: %s, rc=%s",
               create_view_stmt->view_name().c_str(), strrc(rc));
      delete select_stmt_base;
      return rc;
    }
  } while (change_made);

  LOG_INFO("Successfully optimized logical operator for view: %s", 
           create_view_stmt->view_name().c_str());

  // 5. 创建物理算子
  unique_ptr<PhysicalOperator> physical_oper;
  PhysicalPlanGenerator physical_generator;
  rc = physical_generator.create(*logical_oper, physical_oper, session);
  if (OB_FAIL(rc)) {
    LOG_WARN("Failed to create physical operator for view: %s, rc=%s",
             create_view_stmt->view_name().c_str(), strrc(rc));
    delete select_stmt_base;
    return rc;
  }

  // 6. 设置视图的物理算子
  View *view = db->find_view(create_view_stmt->view_name().c_str());
  if (view == nullptr) {
    LOG_WARN("View not found after creation: %s", create_view_stmt->view_name().c_str());
    delete select_stmt_base;
    return RC::INTERNAL;
  }
  view->set_physical_operator(std::move(physical_oper));

  LOG_INFO("Successfully executed CREATE VIEW with optimized physical operator: %s", 
           create_view_stmt->view_name().c_str());

  // 7. 清理 SelectStmt
  delete select_stmt_base;
  
  return RC::SUCCESS;
}
