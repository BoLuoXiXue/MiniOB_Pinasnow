#include "sql/operator/order_by_physical_operator.h"
#include "common/log/log.h"
#include "common/io/io.h"  // 新增：使用 io 工具函数
#include <algorithm>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>

using namespace std;
using namespace common;

OrderByPhysicalOperator::OrderByPhysicalOperator(vector<OrderByNode> &&order_by_nodes, size_t memory_limit_tuples)
    : order_by_nodes_(std::move(order_by_nodes)), memory_limit_tuples_(memory_limit_tuples), merge_finished_(false)
{
  temp_dir_ = "miniob_sort_" + std::to_string(getpid()) + "/";
  // 0755 表示 rwxr-xr-x 权限，所有者有读写执行权限
  mkdir(temp_dir_.c_str(), 0755);
}

OrderByPhysicalOperator::~OrderByPhysicalOperator() { cleanup_temp_files(); }

RC OrderByPhysicalOperator::open(Trx *trx)
{
  return open(trx, nullptr);
}

RC OrderByPhysicalOperator::open(Trx *trx, Tuple *outer_tuple)
{
  // 首先检查和 open 子算子
  if (children_.empty()) {
    LOG_WARN("order by operator has no child");
    return RC::INTERNAL;
  }

  ASSERT(children_.size() == 1, "order by operator only support one child, but got %d", children_.size());

  RC rc = children_[0]->open(trx, outer_tuple);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to open child operator: %s", strrc(rc));
    return rc;
  }

  // Phase 1: 从下层获得 tuple，装满缓冲区后就排序写入临时文件(runs)
  rc = generate_sorted_runs(trx);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to generate sorted runs. rc=%s", strrc(rc));
    return rc;
  }

  // Phase 2: 多路归并所有 runs
  rc = merge_sorted_runs();
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to merge sorted runs. rc=%s", strrc(rc));
    return rc;
  }

  return RC::SUCCESS;
}

RC OrderByPhysicalOperator::generate_sorted_runs(Trx *trx)
{
  // 缓冲区用于存储 tuple
  vector<ValueListTuple> buffer;
  buffer.reserve(memory_limit_tuples_);
  int run_id = 0;
  RC  rc     = RC::SUCCESS;

  while (OB_SUCC(rc = children_[0]->next())) {
    Tuple *tuple = children_[0]->current_tuple();
    if (nullptr == tuple) {
      LOG_WARN("failed to get current tuple");
      return RC::INTERNAL;
    }

    // 取出下层 tuple 的值，存入 ValueListTuple
    ValueListTuple value_tuple;
    rc = ValueListTuple::make(*tuple, value_tuple);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to make value list tuple. rc=%s", strrc(rc));
      return rc;
    }

    buffer.emplace_back(std::move(value_tuple));

    // 如果缓冲区满了，就进行排序并写入临时文件
    if (buffer.size() >= memory_limit_tuples_) {
      // 注意 order by 需要使用稳定排序
      std::stable_sort(buffer.begin(), buffer.end(), [this](const ValueListTuple &left, const ValueListTuple &right) {
        return this->compare_tuples(left, right);
      });

      string filename = generate_temp_filename(run_id++);
      temp_files_.push_back(filename);

      // 使用文件描述符 + writen 函数写入
      // O_TRUNC 如果文件已存在则清空文件内容
      int fd = ::open(filename.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
      if (fd < 0) {
        LOG_WARN("failed to create temp file: %s, errno=%d", filename.c_str(), errno);
        return RC::IOERR_WRITE;
      }

      for (const auto &t : buffer) {
        rc = write_tuple_to_file(fd, t);
        if (rc != RC::SUCCESS) {
          LOG_WARN("failed to write tuple to file");
          ::close(fd);
          return rc;
        }
      }
      ::close(fd);

      buffer.clear();
    }
  }

  if (rc != RC::RECORD_EOF) {
    LOG_WARN("failed to fetch tuples from child. rc=%s", strrc(rc));
    return rc;
  }

  // 处理剩余的 tuple，也是排序并写入临时文件
  if (!buffer.empty()) {
    std::sort(buffer.begin(), buffer.end(), [this](const ValueListTuple &left, const ValueListTuple &right) {
      return this->compare_tuples(left, right);
    });

    string filename = generate_temp_filename(run_id++);
    temp_files_.push_back(filename);

    int fd = ::open(filename.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
      LOG_WARN("failed to create temp file: %s, errno=%d", filename.c_str(), errno);
      return RC::IOERR_WRITE;
    }

    for (const auto &t : buffer) {
      rc = write_tuple_to_file(fd, t);
      if (rc != RC::SUCCESS) {
        LOG_WARN("failed to write tuple to file");
        ::close(fd);
        return rc;
      }
    }
    ::close(fd);
    // 最后清空缓冲区，减少内存占用
    buffer.clear();
  }

  return RC::SUCCESS;
}

RC OrderByPhysicalOperator::merge_sorted_runs()
{
  // 空表检查 - 如果没有生成任何临时文件，说明是空表
  if (temp_files_.empty()) {
    LOG_TRACE("empty result set, no tuples to sort");
    merge_finished_ = true;  // 直接标记为完成
    return RC::SUCCESS;      // 直接返回成功
  }

  // 用所有文件的第一个 tuple 初始化归并上下文，做好准备开始归并
  merge_contexts_.resize(temp_files_.size());

  for (size_t i = 0; i < temp_files_.size(); ++i) {
    merge_contexts_[i].run_id = i;

    // 使用文件描述符打开
    merge_contexts_[i].fd = ::open(temp_files_[i].c_str(), O_RDONLY);
    if (merge_contexts_[i].fd < 0) {
      LOG_WARN("failed to open temp file: %s, errno=%d", temp_files_[i].c_str(), errno);
      return RC::IOERR_READ;
    }
    // 读取第一个 tuple，也就是最小或最大的 tuple
    RC rc = read_tuple_from_file(merge_contexts_[i].fd, merge_contexts_[i].current_tuple);
    if (rc == RC::SUCCESS) {
      merge_contexts_[i].has_data = true;
    } else if (rc == RC::RECORD_EOF) {
      merge_contexts_[i].has_data = false;
    } else {
      LOG_WARN("failed to read tuple from file");
      return rc;
    }
  }

  return RC::SUCCESS;
}

RC OrderByPhysicalOperator::next()
{
  if (merge_finished_) {
    return RC::RECORD_EOF;
  }

  // 线性查找所有文件的当前 tuple 中最小或最大的那个
  int min_index = -1;
  for (size_t i = 0; i < merge_contexts_.size(); ++i) {
    // 该文件已经读完，不参与归并
    if (!merge_contexts_[i].has_data) {
      continue;
    }

    if (min_index == -1 || compare_tuples(merge_contexts_[i].current_tuple, merge_contexts_[min_index].current_tuple)) {
      min_index = i;
    }
  }

  // 所有文件都读完了
  if (min_index == -1) {
    merge_finished_ = true;
    return RC::RECORD_EOF;
  }

  current_result_tuple_ = merge_contexts_[min_index].current_tuple;

  // 读取被获得了 tuple 的文件的下一个 tuple，准备下一次归并
  RC rc = read_tuple_from_file(merge_contexts_[min_index].fd, merge_contexts_[min_index].current_tuple);
  if (rc == RC::RECORD_EOF) {
    merge_contexts_[min_index].has_data = false;
  } else if (rc != RC::SUCCESS) {
    LOG_WARN("failed to read next tuple from file");
    return rc;
  }

  return RC::SUCCESS;
}

RC OrderByPhysicalOperator::close()
{
  // 关闭所有文件描述符
  for (auto &ctx : merge_contexts_) {
    if (ctx.fd >= 0) {
      ::close(ctx.fd);
      ctx.fd = -1;
    }
  }
  merge_contexts_.clear();

  cleanup_temp_files();
  merge_finished_ = false;

  if (!children_.empty()) {
    return children_[0]->close();
  }

  return RC::SUCCESS;
}

Tuple *OrderByPhysicalOperator::current_tuple()
{
  if (merge_finished_) {
    return nullptr;
  }
  return &current_result_tuple_;
}

bool OrderByPhysicalOperator::compare_tuples(const ValueListTuple &left, const ValueListTuple &right) const
{
  for (const OrderByNode &order_by_node : order_by_nodes_) {
    Value left_value;
    Value right_value;

    RC rc = order_by_node.expr->get_value(left, left_value);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to get value from left tuple");
      return false;
    }

    rc = order_by_node.expr->get_value(right, right_value);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to get value from right tuple");
      return false;
    }

    // 处理 NULL 值的排序规则，认为 NULL 最小
    if (left_value.is_null() && right_value.is_null()) {
      continue;  // 都为 NULL，继续比较下一个字段
    } else if (left_value.is_null()) {
      return order_by_node.is_asc;  // NULL 排在最前面
    } else if (right_value.is_null()) {
      return !order_by_node.is_asc;   // NULL 排在最前面
    }

    int cmp_result = left_value.compare(right_value);

    if (cmp_result == 0) {
      continue;
    }

    if (order_by_node.is_asc) {
      return cmp_result < 0;
    } else {
      return cmp_result > 0;
    }
  }

  // 所有排序字段都相等，返回 false 保持稳定性
  return false;
}

RC OrderByPhysicalOperator::write_tuple_to_file(int fd, const ValueListTuple &tuple)
{
  // 写入 cell 数量
  int cell_num = tuple.cell_num();
  int ret      = writen(fd, &cell_num, sizeof(cell_num));
  if (ret != 0) {
    LOG_WARN("failed to write cell_num, errno=%d", ret);
    return RC::IOERR_WRITE;
  }

  // 写入每个 cell 及其 spec
  for (int i = 0; i < cell_num; ++i) {
    // 1. 获取并写入 TupleCellSpec
    TupleCellSpec spec;
    RC            rc = tuple.spec_at(i, spec);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to get spec at index %d", i);
      return rc;
    }

    // 写入 table_name 长度和内容
    const char *table_name = spec.table_name();
    int         table_len  = table_name ? strlen(table_name) : 0;
    ret                    = writen(fd, &table_len, sizeof(table_len));
    if (ret != 0) {
      LOG_WARN("failed to write table_len, errno=%d", ret);
      return RC::IOERR_WRITE;
    }
    if (table_len > 0) {
      ret = writen(fd, table_name, table_len);
      if (ret != 0) {
        LOG_WARN("failed to write table_name, errno=%d", ret);
        return RC::IOERR_WRITE;
      }
    }

    // 写入 field_name 长度和内容
    const char *field_name = spec.field_name();
    int         field_len  = field_name ? strlen(field_name) : 0;
    ret                    = writen(fd, &field_len, sizeof(field_len));
    if (ret != 0) {
      LOG_WARN("failed to write field_len, errno=%d", ret);
      return RC::IOERR_WRITE;
    }
    if (field_len > 0) {
      ret = writen(fd, field_name, field_len);
      if (ret != 0) {
        LOG_WARN("failed to write field_name, errno=%d", ret);
        return RC::IOERR_WRITE;
      }
    }

    // 写入 alias 长度和内容
    const char *alias     = spec.alias();
    int         alias_len = alias ? strlen(alias) : 0;
    ret                   = writen(fd, &alias_len, sizeof(alias_len));
    if (ret != 0) {
      LOG_WARN("failed to write alias_len, errno=%d", ret);
      return RC::IOERR_WRITE;
    }
    if (alias_len > 0) {
      ret = writen(fd, alias, alias_len);
      if (ret != 0) {
        LOG_WARN("failed to write alias, errno=%d", ret);
        return RC::IOERR_WRITE;
      }
    }

    // 2. 获取并写入 Value
    Value cell;
    rc = tuple.cell_at(i, cell);
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to get cell at index %d", i);
      return rc;
    }

    // 写入类型
    AttrType attr_type = cell.attr_type();
    ret                = writen(fd, &attr_type, sizeof(attr_type));
    if (ret != 0) {
      LOG_WARN("failed to write attr_type, errno=%d", ret);
      return RC::IOERR_WRITE;
    }

    // 写入长度
    int length = cell.length();
    ret        = writen(fd, &length, sizeof(length));
    if (ret != 0) {
      LOG_WARN("failed to write length, errno=%d", ret);
      return RC::IOERR_WRITE;
    }

    // 写入数据
    if (length > 0) {
      ret = writen(fd, cell.data(), length);
      if (ret != 0) {
        LOG_WARN("failed to write data, errno=%d", ret);
        return RC::IOERR_WRITE;
      }
    }
  }

  return RC::SUCCESS;
}

RC OrderByPhysicalOperator::read_tuple_from_file(int fd, ValueListTuple &tuple)
{
  // 读取 cell 数量
  int cell_num;
  int ret = readn(fd, &cell_num, sizeof(cell_num));
  if (ret == -1) {
    return RC::RECORD_EOF;  // 文件结束
  }
  if (ret != 0) {
    LOG_WARN("failed to read cell_num, errno=%d", ret);
    return RC::IOERR_READ;
  }

  vector<Value>         cells;
  vector<TupleCellSpec> specs;

  // 读取每个 cell 及其 spec
  for (int i = 0; i < cell_num; ++i) {
    // 1. 读取 TupleCellSpec

    // 读取 table_name
    int table_len;
    ret = readn(fd, &table_len, sizeof(table_len));
    if (ret != 0) {
      LOG_WARN("failed to read table_len, errno=%d", ret);
      return RC::IOERR_READ;
    }

    string table_name;
    if (table_len > 0) {
      char *table_buf = new char[table_len + 1];
      ret             = readn(fd, table_buf, table_len);
      if (ret != 0) {
        delete[] table_buf;
        LOG_WARN("failed to read table_name, errno=%d", ret);
        return RC::IOERR_READ;
      }
      table_buf[table_len] = '\0';
      table_name           = table_buf;
      delete[] table_buf;
    }

    // 读取 field_name
    int field_len;
    ret = readn(fd, &field_len, sizeof(field_len));
    if (ret != 0) {
      LOG_WARN("failed to read field_len, errno=%d", ret);
      return RC::IOERR_READ;
    }

    string field_name;
    if (field_len > 0) {
      char *field_buf = new char[field_len + 1];
      ret             = readn(fd, field_buf, field_len);
      if (ret != 0) {
        delete[] field_buf;
        LOG_WARN("failed to read field_name, errno=%d", ret);
        return RC::IOERR_READ;
      }
      field_buf[field_len] = '\0';
      field_name           = field_buf;
      delete[] field_buf;
    }

    // 读取 alias
    int alias_len;
    ret = readn(fd, &alias_len, sizeof(alias_len));
    if (ret != 0) {
      LOG_WARN("failed to read alias_len, errno=%d", ret);
      return RC::IOERR_READ;
    }

    string alias;
    if (alias_len > 0) {
      char *alias_buf = new char[alias_len + 1];
      ret             = readn(fd, alias_buf, alias_len);
      if (ret != 0) {
        delete[] alias_buf;
        LOG_WARN("failed to read alias, errno=%d", ret);
        return RC::IOERR_READ;
      }
      alias_buf[alias_len] = '\0';
      alias                = alias_buf;
      delete[] alias_buf;
    }

    // 构造 TupleCellSpec
    TupleCellSpec spec(table_name.c_str(), field_name.c_str(), alias.c_str());
    specs.push_back(spec);

    // 2. 读取 Value
    AttrType attr_type;
    int      length;

    // 读取类型
    ret = readn(fd, &attr_type, sizeof(attr_type));
    if (ret != 0) {
      LOG_WARN("failed to read attr_type, errno=%d", ret);
      return RC::IOERR_READ;
    }

    // 读取长度
    ret = readn(fd, &length, sizeof(length));
    if (ret != 0) {
      LOG_WARN("failed to read length, errno=%d", ret);
      return RC::IOERR_READ;
    }

    Value cell;
    cell.set_type(attr_type);

    // 读取数据
    if (length > 0) {
      // char *data = new char[length];
      char *data = nullptr;
      bool is_string_type = (attr_type == AttrType::CHARS || attr_type == AttrType::TEXTS);
      if (is_string_type) {
        data = new char[length + 1]; // 为 \0 分配额外空间
      } else {
        data = new char[length];
      }
      ret = readn(fd, data, length);
      if (ret != 0) {
        delete[] data;
        LOG_WARN("failed to read data, errno=%d", ret);
        return RC::IOERR_READ;
      }
      if (is_string_type) {
        data[length] = '\0'; // 添加空终止符
      }
      cell.set_data(data, length);
      delete[] data;
    }

    cells.push_back(cell);
  }

  tuple.set_cells(cells);
  tuple.set_names(specs);

  return RC::SUCCESS;
}

void OrderByPhysicalOperator::cleanup_temp_files()
{
  for (const string &filename : temp_files_) {
    remove(filename.c_str());
  }
  temp_files_.clear();

  if (!temp_dir_.empty()) {
    rmdir(temp_dir_.c_str());
  }
}

string OrderByPhysicalOperator::generate_temp_filename(int run_id)
{
  return temp_dir_ + "run_" + std::to_string(run_id) + ".tmp";
}