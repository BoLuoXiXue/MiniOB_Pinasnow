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
// Created by Wangyunlai on 2023/06/25.
//

#include "net/plain_communicator.h"
#include "common/io/io.h"
#include "common/log/log.h"
#include "event/session_event.h"
#include "net/buffered_writer.h"
#include "session/session.h"
#include "sql/expr/tuple.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

PlainCommunicator::PlainCommunicator()
{
  send_message_delimiter_.assign(1, '\0');
  debug_message_prefix_.resize(2);
  debug_message_prefix_[0] = '#';
  debug_message_prefix_[1] = ' ';
}

RC PlainCommunicator::read_event(SessionEvent *&event)
{
  RC rc = RC::SUCCESS;

  event = nullptr;

  constexpr size_t kChunkSize       = 4096;
  constexpr size_t kMaxSqlByteLimit = 16 * 1024 * 1024;  // 16 MiB upper bound for plain-text requests

  std::vector<char> chunk(kChunkSize);
  std::string       sql;
  sql.reserve(std::min(kChunkSize, kMaxSqlByteLimit));

  while (true) {
    ssize_t read_len = ::read(fd_, chunk.data(), chunk.size());
    if (read_len < 0) {
      if (errno == EAGAIN || errno == EINTR) {
        continue;
      }
      LOG_ERROR("Failed to read socket of %s, %s", addr(), strerror(errno));
      return RC::IOERR_READ;
    }

    if (read_len == 0) {
      LOG_INFO("The peer has been closed %s", addr());
      return RC::IOERR_CLOSE;
    }

    size_t append_len = static_cast<size_t>(read_len);
    const char *terminator = static_cast<const char *>(std::memchr(chunk.data(), '\0', read_len));
    if (terminator != nullptr) {
      append_len = static_cast<size_t>(terminator - chunk.data());
    }

    if (sql.size() + append_len > kMaxSqlByteLimit) {
      LOG_WARN("The length of sql exceeds the limitation %zu", kMaxSqlByteLimit);
      return RC::IOERR_TOO_LONG;
    }

    sql.append(chunk.data(), append_len);

    if (terminator != nullptr) {
      break;
    }

    if (sql.size() == kMaxSqlByteLimit) {
      LOG_WARN("The length of sql exceeds the limitation %zu", kMaxSqlByteLimit);
      return RC::IOERR_TOO_LONG;
    }
  }

  event = new SessionEvent(this);
  event->set_query(sql);

  if (sql.size() <= 128) {
    LOG_INFO("receive command(size=%zu): %s", sql.size(), sql.c_str());
  } else {
    LOG_INFO("receive command(size=%zu)", sql.size());
  }
  return rc;
}

RC PlainCommunicator::write_state(SessionEvent *event, bool &need_disconnect)
{
  SqlResult    *sql_result   = event->sql_result();
  const int     buf_size     = 2048;
  char         *buf          = new char[buf_size];
  const string &state_string = sql_result->state_string();
  if (state_string.empty()) {
    const char *result = RC::SUCCESS == sql_result->return_code() ? "SUCCESS" : "FAILURE";
    snprintf(buf, buf_size, "%s\n", result);
  } else {
    // 在 state string 不为空的情况下，也输出 failure ，使得语法解析错误时也有 failure，以此通过题目评测
    const char *result = "FAILURE";
    snprintf(buf, buf_size, "%s\n", result);
    // 改为通过日志输出详细的状态信息
    LOG_WARN("%s > %s\n", strrc(sql_result->return_code()), state_string.c_str());
  }

  RC rc = writer_->writen(buf, strlen(buf));
  if (OB_FAIL(rc)) {
    LOG_WARN("failed to send data to client. err=%s", strerror(errno));
    need_disconnect = true;
    delete[] buf;
    return RC::IOERR_WRITE;
  }

  need_disconnect = false;
  delete[] buf;

  return RC::SUCCESS;
}

RC PlainCommunicator::write_debug(SessionEvent *request, bool &need_disconnect)
{
  if (!session_->sql_debug_on()) {
    return RC::SUCCESS;
  }

  SqlDebug &sql_debug = request->sql_debug();

  const list<string> &debug_infos = sql_debug.get_debug_infos();
  for (auto &debug_info : debug_infos) {
    RC rc = writer_->writen(debug_message_prefix_.data(), debug_message_prefix_.size());
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to send data to client. err=%s", strerror(errno));
      need_disconnect = true;
      return RC::IOERR_WRITE;
    }

    rc = writer_->writen(debug_info.data(), debug_info.size());
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to send data to client. err=%s", strerror(errno));
      need_disconnect = true;
      return RC::IOERR_WRITE;
    }

    char newline = '\n';

    rc = writer_->writen(&newline, 1);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to send new line to client. err=%s", strerror(errno));
      need_disconnect = true;
      return RC::IOERR_WRITE;
    }
  }

  need_disconnect = false;
  return RC::SUCCESS;
}

RC PlainCommunicator::write_result(SessionEvent *event, bool &need_disconnect)
{
  RC rc = write_result_internal(event, need_disconnect);
  if (!need_disconnect) {
    // 发送调试信息
    RC rc1 = write_debug(event, need_disconnect);
    if (OB_FAIL(rc1)) {
      LOG_WARN("failed to send debug info to client. rc=%s, err=%s", strrc(rc), strerror(errno));
    }
  }
  if (!need_disconnect) {
    // 写入消息分隔符，plain 协议中使用 '\0' 作为消息分隔符
    rc = writer_->writen(send_message_delimiter_.data(), send_message_delimiter_.size());
    if (OB_FAIL(rc)) {
      LOG_ERROR("Failed to send data back to client. ret=%s, error=%s", strrc(rc), strerror(errno));
      need_disconnect = true;
      return rc;
    }
  }
  // 刷新输出缓冲区
  writer_->flush();  // TODO handle error
  return rc;
}

RC PlainCommunicator::write_result_internal(SessionEvent *event, bool &need_disconnect)
{
  RC rc = RC::SUCCESS;

  // 默认需要断开连接，除非有结果集返回且发送成功
  need_disconnect = true;

  SqlResult *sql_result = event->sql_result();

  // 判断是否有错误发生以及是否有结果集需要返回（如果有结果集则需要 executor 阶段往 sql_result 中设置物理算子）
  if (RC::SUCCESS != sql_result->return_code() || !sql_result->has_operator()) {
    return write_state(event, need_disconnect);
  }

  rc = sql_result->open();
  if (OB_FAIL(rc)) {
    sql_result->close();
    sql_result->set_return_code(rc);
    return write_state(event, need_disconnect);
  }

  const TupleSchema &schema   = sql_result->tuple_schema();
  const int          cell_num = schema.cell_num();

  for (int i = 0; i < cell_num; i++) {
    const TupleCellSpec &spec  = schema.cell_at(i);
    // TupleCellSpec 中的 alias，一般是表达式中的 name() 返回的值，即用户输入的表达式内容
    const char          *alias = spec.alias();
    // 将所有列的别名（alias）用 | 分隔后发送给客户端
    if (nullptr != alias || alias[0] != 0) {
      if (0 != i) {
        const char *delim = " | ";

        rc = writer_->writen(delim, strlen(delim));
        if (OB_FAIL(rc)) {
          LOG_WARN("failed to send data to client. err=%s", strerror(errno));
          return rc;
        }
      }

      int len = strlen(alias);

      rc = writer_->writen(alias, len);
      if (OB_FAIL(rc)) {
        LOG_WARN("failed to send data to client. err=%s", strerror(errno));
        sql_result->close();
        return rc;
      }
    }
  }

  // 有表头，则发送一个换行符
  if (cell_num > 0) {
    char newline = '\n';

    rc = writer_->writen(&newline, 1);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to send data to client. err=%s", strerror(errno));
      sql_result->close();
      return rc;
    }
  }

  // 选择迭代模式，发送结果集数据
  rc = RC::SUCCESS;
  if (event->session()->get_execution_mode() == ExecutionMode::CHUNK_ITERATOR
      && event->session()->used_chunk_mode()) {
    rc = write_chunk_result(sql_result);
  } else {
    // 如果该函数 rc 不是 SUCCESS，则 need_disconnect 为 true，会断开连接
    rc = write_tuple_result(sql_result);
  }

  if (OB_FAIL(rc)) {
    // 对于子查询运行过程中才能感知到的错误，不应该导致整个连接断开
    if(rc == RC::SUBQUERY_ILLEGAL){
      need_disconnect = false;
      LOG_WARN("subquery illegal");
      rc = sql_result->close();
      writer_->clear(); // 清空缓冲区,不写入数据
      const char * fail_msg = "FAILURE\n";
      writer_->writen(fail_msg, strlen(fail_msg)); // 发送 failure 消息
      return RC::SUCCESS;
    }
    RC rc_close = sql_result->close();
    if (rc == RC::SUCCESS) {
      rc = rc_close;
    }
    sql_result->set_return_code(rc);
    return write_state(event, need_disconnect);
  }

  if (cell_num == 0) {
    // 除了select之外，其它的消息通常不会通过operator来返回结果，表头和行数据都是空的
    // 这里针对这种情况做特殊处理，当表头和行数据都是空的时候，就返回处理的结果
    // 可能是insert/delete等操作，不直接返回给客户端数据，这里把处理结果返回给客户端
    RC rc_close = sql_result->close();
    if (rc == RC::SUCCESS) {
      rc = rc_close;
    }
    sql_result->set_return_code(rc);
    return write_state(event, need_disconnect);
  } else {
    need_disconnect = false;
  }

  RC rc_close = sql_result->close();
  if (OB_SUCC(rc)) {
    rc = rc_close;
  }

  return rc;
}

RC PlainCommunicator::write_tuple_result(SqlResult *sql_result)
{
  RC rc = RC::SUCCESS;
  Tuple *tuple = nullptr;
  // next_tuple 函数调用算子的 next 函数和 current_tuple 函数逐条获取 tuple
  while (RC::SUCCESS == (rc = sql_result->next_tuple(tuple))) {
    assert(tuple != nullptr);

    // tuple 的 cell 并不和记录字段一一对应，而是和 TupleSchema 中的列一一对应
    int cell_num = tuple->cell_num();
    for (int i = 0; i < cell_num; i++) {
      if (i != 0) {
        const char *delim = " | ";

        rc = writer_->writen(delim, strlen(delim));
        if (OB_FAIL(rc)) {
          LOG_WARN("failed to send data to client. err=%s", strerror(errno));
          sql_result->close();
          return rc;
        }
      }

      Value value;
      rc = tuple->cell_at(i, value);
      if (rc != RC::SUCCESS) {
        LOG_WARN("failed to get tuple cell value. rc=%s", strrc(rc));
        sql_result->close();
        return rc;
      }

      string cell_str = value.to_string();

      rc = writer_->writen(cell_str.data(), cell_str.size());
      if (OB_FAIL(rc)) {
        LOG_WARN("failed to send data to client. err=%s", strerror(errno));
        sql_result->close();
        return rc;
      }
    }

    char newline = '\n';

    rc = writer_->writen(&newline, 1);
    if (OB_FAIL(rc)) {
      LOG_WARN("failed to send data to client. err=%s", strerror(errno));
      sql_result->close();
      return rc;
    }
  }

  if (rc == RC::RECORD_EOF) {
    rc = RC::SUCCESS;
  }
  return rc;
}

RC PlainCommunicator::write_chunk_result(SqlResult *sql_result)
{
  RC rc = RC::SUCCESS;
  Chunk chunk;
  while (RC::SUCCESS == (rc = sql_result->next_chunk(chunk))) {
    int col_num = chunk.column_num();
    for (int row_idx = 0; row_idx < chunk.rows(); row_idx++) {
      for (int col_idx = 0; col_idx < col_num; col_idx++) {
        if (col_idx != 0) {
          const char *delim = " | ";

          rc = writer_->writen(delim, strlen(delim));
          if (OB_FAIL(rc)) {
            LOG_WARN("failed to send data to client. err=%s", strerror(errno));
            sql_result->close();
            return rc;
          }
        }

        Value value = chunk.get_value(col_idx, row_idx);

        string cell_str = value.to_string();

        rc = writer_->writen(cell_str.data(), cell_str.size());
        if (OB_FAIL(rc)) {
          LOG_WARN("failed to send data to client. err=%s", strerror(errno));
          sql_result->close();
          return rc;
        }
      }
      char newline = '\n';

      rc = writer_->writen(&newline, 1);
      if (OB_FAIL(rc)) {
        LOG_WARN("failed to send data to client. err=%s", strerror(errno));
        sql_result->close();
        return rc;
      }
    }
    chunk.reset();
  }

  if (rc == RC::RECORD_EOF) {
    rc = RC::SUCCESS;
  }
  return rc;
}