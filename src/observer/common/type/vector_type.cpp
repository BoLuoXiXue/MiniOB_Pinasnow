/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "common/type/vector_type.h"
#include "common/type/vector_data.h"
#include "common/value.h"
#include "common/lang/sstream.h"
#include <iomanip>
#include <algorithm>
#include <cctype>
#include <cstring>

int VectorType::compare(const Value &left, const Value &right) const
{
  // VECTOR 类型不支持比较操作（除相等性比较外）
  // 在查询执行时，如果尝试进行 <, >, <=, >= 等比较会失败
  // 只有 = 和 != 比较在某些上下文中可能被支持
  return INT32_MAX; // 表示不支持比较
}

RC VectorType::to_string(const Value &val, string &result) const
{
  if (val.attr_type() != AttrType::VECTORS) {
    return RC::INVALID_ARGUMENT;
  }

  const char *data = val.data();
  if (data == nullptr) {
    return RC::INVALID_ARGUMENT;
  }

  int dimension = *(int32_t *)data;
  const float *values = (const float *)(data + sizeof(int32_t));

  result = "[";
  for (int i = 0; i < dimension; i++) {
    if (i > 0)
      result += ", ";

    // 使用科学计数法格式化，保留5位小数
    std::ostringstream oss;
    oss << std::scientific << std::setprecision(5) << values[i];
    result += oss.str();
  }
  result += "]";

  return RC::SUCCESS;
}

RC VectorType::parse_vector_from_string(const string &str, vector<float> &vec) const
{
  // 去除空格
  string trimmed;
  trimmed.reserve(str.size());

  for (char c : str) {
    if (!std::isspace(static_cast<unsigned char>(c))) {
      trimmed += c;
    }
  }

  // 检查格式：必须以 [ 开头，] 结尾
  if (trimmed.empty() || trimmed[0] != '[' || trimmed.back() != ']') {
    return RC::INVALID_ARGUMENT;
  }

  // 提取中间内容
  string content = trimmed.substr(1, trimmed.size() - 2);
  if (content.empty()) {
    return RC::INVALID_ARGUMENT;
  }

  // 按逗号分割
  vec.clear();
  size_t start = 0;
  size_t end = content.find(',');

  while (end != string::npos) {
    string token = content.substr(start, end - start);
    try {
      vec.push_back(std::stof(token));
    } catch (...) {
      return RC::INVALID_ARGUMENT;
    }
    start = end + 1;
    end = content.find(',', start);
  }

  // 处理最后一个元素
  if (start < content.size()) {
    string token = content.substr(start);
    try {
      vec.push_back(std::stof(token));
    } catch (...) {
      return RC::INVALID_ARGUMENT;
    }
  }

  if (vec.empty()) {
    return RC::INVALID_ARGUMENT;
  }

  return RC::SUCCESS;
}

RC VectorType::set_value_from_str(Value &val, const string &data) const
{
  vector<float> vec;
  RC rc = parse_vector_from_string(data, vec);
  if (rc != RC::SUCCESS) {
    return rc;
  }
  
  val.set_vector(vec);
  return RC::SUCCESS;
}
