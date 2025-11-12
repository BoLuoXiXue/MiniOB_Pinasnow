# MiniOB 向量类型实现详细指南

## 概述

本文档详细描述如何在 MiniOB 中实现向量（VECTOR）类型，包括表的创建、数据插入、距离计算函数以及向量与字符串的转换函数。

## VECTOR 类型规范

VECTOR 是一种结构，最多可以容纳指定数量的条目 N，定义如下：

```
VECTOR(N)
```

每个条目是一个 4 字节（单精度）浮点数值。

- **默认长度**：2048 条目
- **最大条目数**：16383
- **声明方式**：
  - 使用默认长度：`VECTOR`（不带括号）
  - 指定长度：`VECTOR(N)`，其中 N > 0
  - 空括号语法 `VECTOR()` 将引发语法错误

### VECTOR 比较操作

VECTOR 不能与任何其他类型进行比较。它可以与其他 VECTOR 进行相等性比较，但不支持其他比较操作（如 `<`, `>`, `<=`, `>=`）。

## 目标功能

1. **支持创建包含向量类型的表**
   ```sql
   CREATE TABLE items (id int, embedding vector(3));
   CREATE TABLE items_default (id int, embedding vector); -- 使用默认长度 2048
   ```

2. **支持插入向量类型的记录**
   ```sql
   INSERT INTO items VALUES (1, STRING_TO_VECTOR('[1,2,3]'));
   ```

3. **实现距离表达式计算**
   ```sql
   SELECT DISTANCE(STRING_TO_VECTOR('[1,2,3]'), STRING_TO_VECTOR('[2,3,4]'), 'COSINE') AS dist;
   ```

4. **实现向量转换函数**
   - `STRING_TO_VECTOR(string)`: 将字符串转换为向量
   - `VECTOR_TO_STRING(vector)`: 将向量转换为字符串
   - `TO_VECTOR(string)`: `STRING_TO_VECTOR` 的同义词
   - `FROM_VECTOR(vector)`: `VECTOR_TO_STRING` 的同义词

5. **完整查询示例**
   ```sql
   SELECT ID, VECTOR_TO_STRING(C1) AS VEC_STR, 
          DISTANCE(C1, STRING_TO_VECTOR('[1, 2, 3]'), 'EUCLIDEAN') AS DIST_EUC 
   FROM TEST;
   ```

## SQL 函数详解

### DISTANCE(vector, vector, string)

计算两个向量之间的距离，根据指定的计算方法。

**参数：**
- `vector`: VECTOR 数据类型的列或表达式
- `vector`: VECTOR 数据类型的输入查询向量
- `string`: 距离度量方式（必须加引号），支持：
  - `"COSINE"`: 余弦距离
  - `"EUCLIDEAN"`: 欧几里得距离  
  - `"DOT"`: 内积（点积）

**同义词：** `VECTOR_DISTANCE`

**示例：**
```sql
SELECT DISTANCE(STRING_TO_VECTOR("[1.01231, 2.0123123, 3.0123123, 4.01231231]"), 
                STRING_TO_VECTOR("[1, 2, 3, 4]"), "COSINE");
```

**距离计算公式：**

- **余弦距离 (COSINE)**: `1 - (A·B) / (||A|| × ||B||)`
- **欧几里得距离 (EUCLIDEAN)**: `√Σ(Ai - Bi)²`  
- **内积 (DOT)**: `Σ(Ai × Bi)`

### STRING_TO_VECTOR(string)

将向量的字符串表示转换为二进制形式。

**参数：**
- `string`: 符合格式的向量字符串表示

**同义词：** `TO_VECTOR`

**字符串格式：**
- 用方括号 `[]` 包围
- 逗号分隔的浮点数值
- 支持十进制和科学记数法
- 空白字符会被自动修剪

**示例：**
```sql
SELECT STRING_TO_VECTOR('[1.05, -17.8, 32]');
SELECT TO_VECTOR('  [1, 2, 3]  ');  -- 空白字符被修剪
```

### VECTOR_TO_STRING(vector)

获取 VECTOR 列的字符串表示。

**参数：**
- `vector`: VECTOR 数据类型的列或表达式

**同义词：** `FROM_VECTOR`

**输出格式：**
- 使用科学记数法
- 保留5位小数
- 最大输出大小：262128 字节（16 × 16383）

**示例：**
```sql
SELECT VECTOR_TO_STRING(STRING_TO_VECTOR("[1.05, -17.8, 32]"));
-- 输出: [-1.05000e+00, -1.78000e+01, 3.20000e+01]
```

## 实现方案

### 1. 向量类型基础实现

#### 1.1 向量数据存储格式

向量在内存中的存储格式设计：

```cpp
// src/observer/common/type/vector_data.h
struct VectorData {
    int32_t dimension;      // 向量维度
    float data[0];          // 柔性数组，实际存储向量元素
};

// 计算向量数据所需的字节数
inline size_t vector_data_size(int dimension) {
    return sizeof(int32_t) + dimension * sizeof(float);
}
```

**存储布局说明：**
- 前4字节：存储向量维度（int32_t）
- 后续字节：连续存储所有浮点数元素（每个4字节）
- 例如：VECTOR(3) 需要 4 + 3×4 = 16 字节
- 最大向量：VECTOR(16383) 需要 4 + 16383×4 = 65540 字节

**向量长度限制：**
- 默认维度：2048（当声明为 `VECTOR` 时）
- 最大维度：16383
- 最小维度：1（不能为0或负数）

#### 1.2 更新 AttrType 枚举（已完成）

在 `src/observer/common/type/attr_type.h` 中，`VECTORS` 类型已经定义：

```cpp
enum class AttrType
{
  UNDEFINED,
  CHARS,     
  INTS,      
  FLOATS,    
  VECTORS,   // 已存在
  BOOLEANS,  
  DATES,     
  TEXTS,     
  MAXTYPE,   
};
```

#### 1.3 完善 VectorType 类

更新 `src/observer/common/type/vector_type.h` 和 `vector_type.cpp`：

```cpp
// vector_type.h
class VectorType : public DataType
{
public:
  VectorType() : DataType(AttrType::VECTORS) {}
  virtual ~VectorType() {}

  int compare(const Value &left, const Value &right) const override;
  
  // 向量类型的算术运算返回 UNSUPPORTED
  RC add(const Value &left, const Value &right, Value &result) const override { 
    return RC::UNSUPPORTED; 
  }
  RC subtract(const Value &left, const Value &right, Value &result) const override { 
    return RC::UNSUPPORTED; 
  }
  RC multiply(const Value &left, const Value &right, Value &result) const override { 
    return RC::UNSUPPORTED; 
  }

  RC to_string(const Value &val, string &result) const override;
  
  RC set_value_from_str(Value &val, const string &data) const override;
  
  // 从字符串解析向量，格式：[1.0, 2.0, 3.0]
  RC parse_vector_from_string(const string &str, vector<float> &vec) const;
  
  // 将向量格式化为字符串，使用科学计数法
  string format_vector_to_string(const char *data, int dimension) const;
  
  // VECTOR 类型比较限制：只能与其他 VECTOR 进行相等性比较
  int compare(const Value &left, const Value &right) const override;
```

```cpp
// vector_type.cpp 关键实现
RC VectorType::to_string(const Value &val, string &result) const
{
  if (val.attr_type() != AttrType::VECTORS) {
    return RC::INVALID_ARGUMENT;
  }
  
  const char *data = val.data();
  int dimension = *(int32_t*)data;
  const float *values = (const float*)(data + sizeof(int32_t));
  
  result = "[";
  for (int i = 0; i < dimension; i++) {
    if (i > 0) result += ", ";
    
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
  string trimmed = str;
  trimmed.erase(remove_if(trimmed.begin(), trimmed.end(), ::isspace), trimmed.end());
  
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
  string token = content.substr(start);
  try {
    vec.push_back(std::stof(token));
  } catch (...) {
    return RC::INVALID_ARGUMENT;
  }
  
  return RC::SUCCESS;
}

int VectorType::compare(const Value &left, const Value &right) const
{
  // VECTOR 类型不支持比较操作（除相等性比较外）
  // 在查询执行时，如果尝试进行 <, >, <=, >= 等比较会失败
  // 只有 = 和 != 比较在某些上下文中可能被支持
  return INT32_MAX; // 表示不支持比较
}

#### 1.3.1 浮点数格式化辅助函数

为了提高代码的可维护性和一致性，可以将向量元素格式化逻辑提取为独立的辅助函数。这个函数负责将单个浮点数格式化为科学计数法字符串。

**实现位置**：在 `src/observer/common/type/vector_type.cpp` 中添加以下辅助函数：

```cpp
// 在 VectorType 类中添加私有辅助函数
std::string VectorType::formatFloatToString(float value) const {
    std::ostringstream oss;
    // 设置格式：
    oss << std::scientific    // 科学计数法
        << std::setprecision(5)  // 保留 5 位小数，例如 3.61000
        << value;
    return oss.str();
}
```

**在类声明中添加**：在 `src/observer/common/type/vector_type.h` 的 `VectorType` 类中添加：

```cpp
private:
  // 辅助函数：格式化单个浮点数为科学计数法字符串
  std::string formatFloatToString(float value) const;
```

**更新 to_string 方法**：修改 `VectorType::to_string` 方法以使用新的辅助函数：

```cpp
RC VectorType::to_string(const Value &val, string &result) const
{
  if (val.attr_type() != AttrType::VECTORS) {
    return RC::INVALID_ARGUMENT;
  }
  
  const char *data = val.data();
  int dimension = *(int32_t*)data;
  const float *values = (const float*)(data + sizeof(int32_t));
  
  result = "[";
  for (int i = 0; i < dimension; i++) {
    if (i > 0) result += ", ";
    result += formatFloatToString(values[i]);
  }
  result += "]";
  
  return RC::SUCCESS;
}
```

**优势**：
- 提高代码可读性：格式化逻辑集中在一个地方
- 便于维护：如果需要调整格式，只需修改一个函数
- 保证一致性：所有向量输出使用相同的格式化规则
- 便于测试：可以单独测试格式化函数

RC VectorType::parse_vector_from_string(const string &str, vector<float> &vec) const
{
  // 去除空格
  string trimmed = str;
  trimmed.erase(remove_if(trimmed.begin(), trimmed.end(), ::isspace), trimmed.end());
  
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
  string token = content.substr(start);
  try {
    vec.push_back(std::stof(token));
  } catch (...) {
    return RC::INVALID_ARGUMENT;
  }
  
  return RC::SUCCESS;
}

int VectorType::compare(const Value &left, const Value &right) const
{
  // VECTOR 类型不支持比较操作（除相等性比较外）
  // 在查询执行时，如果尝试进行 <, >, <=, >= 等比较会失败
  // 只有 = 和 != 比较在某些上下文中可能被支持
  return INT32_MAX; // 表示不支持比较
}
```

#### 1.4 扩展 Value 类

在 `src/observer/common/value.h` 和 `value.cpp` 中添加向量支持：

```cpp
// value.h 新增方法
class Value {
public:
  // 现有方法...
  
  // 新增向量相关方法
  void set_vector(const vector<float> &vec);
  void set_vector(const char *data, int dimension);
  vector<float> get_vector() const;
  int get_vector_dimension() const;
};
```

```cpp
// value.cpp 实现
void Value::set_vector(const vector<float> &vec)
{
  reset();
  
  int dimension = vec.size();
  int total_size = sizeof(int32_t) + dimension * sizeof(float);
  
  char *data = new char[total_size];
  *(int32_t*)data = dimension;
  memcpy(data + sizeof(int32_t), vec.data(), dimension * sizeof(float));
  
  attr_type_ = AttrType::VECTORS;
  length_ = total_size;
  value_.pointer_value_ = data;
  own_data_ = true;
}

void Value::set_vector(const char *data, int dimension)
{
  reset();
  
  int total_size = sizeof(int32_t) + dimension * sizeof(float);
  char *new_data = new char[total_size];
  memcpy(new_data, data, total_size);
  
  attr_type_ = AttrType::VECTORS;
  length_ = total_size;
  value_.pointer_value_ = new_data;
  own_data_ = true;
}

vector<float> Value::get_vector() const
{
  if (attr_type_ != AttrType::VECTORS) {
    return vector<float>();
  }
  
  const char *data = value_.pointer_value_;
  int dimension = *(int32_t*)data;
  const float *values = (const float*)(data + sizeof(int32_t));
  
  return vector<float>(values, values + dimension);
}

int Value::get_vector_dimension() const
{
  if (attr_type_ != AttrType::VECTORS) {
    return 0;
  }
  
  const char *data = value_.pointer_value_;
  return *(int32_t*)data;
}
```

### 2. SQL 解析层实现

#### 2.1 词法分析器更新

在 `src/observer/sql/parser/lex_sql.l` 中已经有 `VECTOR_T` token：

```lex
VECTOR                                  RETURN_TOKEN(VECTOR_T);
```

无需修改，已支持。

#### 2.2 语法分析器更新（已完成）

在 `src/observer/sql/parser/yacc_sql.y` 中已经支持：

```yacc
type:
    INT_T      { $$ = static_cast<int>(AttrType::INTS); }
    | STRING_T { $$ = static_cast<int>(AttrType::CHARS); }
    | FLOAT_T  { $$ = static_cast<int>(AttrType::FLOATS); }
    | VECTOR_T { $$ = static_cast<int>(AttrType::VECTORS); }  // 已存在
    | DATE_T   { $$ = static_cast<int>(AttrType::DATES); }
    | TEXT_T   { $$ = static_cast<int>(AttrType::TEXTS); }
    ;
```

### 3. 函数表达式实现

#### 3.1 设计函数表达式基类

创建新文件 `src/observer/sql/expr/function_expression.h`：

```cpp
#pragma once

#include "sql/expr/expression.h"
#include "common/lang/string.h"
#include "common/lang/vector.h"

/**
 * @brief 函数表达式类型
 */
enum class FunctionType
{
  STRING_TO_VECTOR,
  VECTOR_TO_STRING,
  DISTANCE,
};

/**
 * @brief 函数表达式基类
 */
class FunctionExpr : public Expression
{
public:
  FunctionExpr(FunctionType func_type, vector<unique_ptr<Expression>> &&args)
    : func_type_(func_type), arguments_(std::move(args)) {}
  
  virtual ~FunctionExpr() = default;
  
  ExprType type() const override { return ExprType::FUNCTION; }
  
  FunctionType function_type() const { return func_type_; }
  
  const vector<unique_ptr<Expression>> &arguments() const { return arguments_; }
  
protected:
  FunctionType func_type_;
  vector<unique_ptr<Expression>> arguments_;
};

/**
 * @brief STRING_TO_VECTOR 函数表达式
 * @details 将字符串 '[1.0, 2.0, 3.0]' 转换为向量
 * 同义词：TO_VECTOR()
 */
class StringToVectorExpr : public FunctionExpr
{
public:
  StringToVectorExpr(unique_ptr<Expression> arg);
  
  unique_ptr<Expression> copy() const override;
  
  AttrType value_type() const override { return AttrType::VECTORS; }
  
  RC get_value(const Tuple &tuple, Value &value) const override;
  
  RC try_get_value(Value &value) const override;
};

/**
 * @brief VECTOR_TO_STRING 函数表达式
 * @details 将向量转换为字符串格式 '[-4.94000e+00, 9.23000e+00]'
 * 同义词：FROM_VECTOR()
 * 输出最大大小：262128 字节（16 * 16383）
 */
class VectorToStringExpr : public FunctionExpr
{
public:
  VectorToStringExpr(unique_ptr<Expression> arg);
  
  unique_ptr<Expression> copy() const override;
  
  AttrType value_type() const override { return AttrType::CHARS; }
  
  RC get_value(const Tuple &tuple, Value &value) const override;
};

/**
 * @brief DISTANCE 函数表达式
 * @details 计算两个向量之间的距离
 * DISTANCE(vector, vector, string) 或 VECTOR_DISTANCE(vector, vector, string)
 * 支持的距离度量：COSINE、EUCLIDEAN、DOT
 */
class DistanceExpr : public FunctionExpr
{
public:
  enum class DistanceType {
    COSINE,     // 余弦距离
    EUCLIDEAN,  // L2 距离（欧几里得距离）
    DOT         // 内积（点积）
  };
  
  DistanceExpr(unique_ptr<Expression> v1, unique_ptr<Expression> v2, DistanceType dist_type);
  
  unique_ptr<Expression> copy() const override;
  
  AttrType value_type() const override { return AttrType::FLOATS; }
  
  RC get_value(const Tuple &tuple, Value &value) const override;
  
  RC try_get_value(Value &value) const override;
  
private:
  // 计算余弦距离: 1 - cosine_similarity
  float compute_cosine_distance(const vector<float> &v1, const vector<float> &v2) const;
  
  // 计算欧几里得距离 (L2 距离)
  float compute_euclidean_distance(const vector<float> &v1, const vector<float> &v2) const;
  
  // 计算点积 (内积)
  float compute_dot_product(const vector<float> &v1, const vector<float> &v2) const;
  
  DistanceType distance_type_;
};
```

#### 3.2 实现函数表达式

创建 `src/observer/sql/expr/function_expression.cpp`：

```cpp
#include "sql/expr/function_expression.h"
#include "common/type/vector_type.h"
#include "sql/expr/tuple.h"
#include <cmath>

// ========== StringToVectorExpr ==========

StringToVectorExpr::StringToVectorExpr(unique_ptr<Expression> arg)
  : FunctionExpr(FunctionType::STRING_TO_VECTOR, 
                 vector<unique_ptr<Expression>>{std::move(arg)})
{
}

unique_ptr<Expression> StringToVectorExpr::copy() const
{
  return make_unique<StringToVectorExpr>(arguments_[0]->copy());
}

RC StringToVectorExpr::get_value(const Tuple &tuple, Value &value) const
{
  Value arg_value;
  RC rc = arguments_[0]->get_value(tuple, arg_value);
  if (rc != RC::SUCCESS) {
    return rc;
  }
  
  // 参数必须是字符串
  if (arg_value.attr_type() != AttrType::CHARS) {
    return RC::INVALID_ARGUMENT;
  }
  
  string str = arg_value.get_string();
  
  // 解析向量
  vector<float> vec;
  VectorType vector_type;
  rc = vector_type.parse_vector_from_string(str, vec);
  if (rc != RC::SUCCESS) {
    return rc;
  }
  
  // 设置结果
  value.set_vector(vec);
  return RC::SUCCESS;
}

RC StringToVectorExpr::try_get_value(Value &value) const
{
  Value arg_value;
  RC rc = arguments_[0]->try_get_value(arg_value);
  if (rc != RC::SUCCESS) {
    return rc;
  }
  
  if (arg_value.attr_type() != AttrType::CHARS) {
    return RC::INVALID_ARGUMENT;
  }
  
  string str = arg_value.get_string();
  vector<float> vec;
  VectorType vector_type;
  rc = vector_type.parse_vector_from_string(str, vec);
  if (rc != RC::SUCCESS) {
    return rc;
  }
  
  value.set_vector(vec);
  return RC::SUCCESS;
}

// ========== VectorToStringExpr ==========

VectorToStringExpr::VectorToStringExpr(unique_ptr<Expression> arg)
  : FunctionExpr(FunctionType::VECTOR_TO_STRING,
                 vector<unique_ptr<Expression>>{std::move(arg)})
{
}

unique_ptr<Expression> VectorToStringExpr::copy() const
{
  return make_unique<VectorToStringExpr>(arguments_[0]->copy());
}

RC VectorToStringExpr::get_value(const Tuple &tuple, Value &value) const
{
  Value arg_value;
  RC rc = arguments_[0]->get_value(tuple, arg_value);
  if (rc != RC::SUCCESS) {
    return rc;
  }
  
  // 参数必须是向量
  if (arg_value.attr_type() != AttrType::VECTORS) {
    return RC::INVALID_ARGUMENT;
  }
  
  // 转换为字符串
  string result;
  VectorType vector_type;
  rc = vector_type.to_string(arg_value, result);
  if (rc != RC::SUCCESS) {
    return rc;
  }
  
  value.set_string(result.c_str(), result.length());
  return RC::SUCCESS;
}

// ========== DistanceExpr ==========

DistanceExpr::DistanceExpr(unique_ptr<Expression> v1, unique_ptr<Expression> v2, 
                           DistanceType dist_type)
  : FunctionExpr(FunctionType::DISTANCE,
                 vector<unique_ptr<Expression>>{std::move(v1), std::move(v2)}),
    distance_type_(dist_type)
{
}

unique_ptr<Expression> DistanceExpr::copy() const
{
  return make_unique<DistanceExpr>(arguments_[0]->copy(), 
                                   arguments_[1]->copy(), 
                                   distance_type_);
}

RC DistanceExpr::get_value(const Tuple &tuple, Value &value) const
{
  Value v1_value, v2_value;
  
  RC rc = arguments_[0]->get_value(tuple, v1_value);
  if (rc != RC::SUCCESS) return rc;
  
  rc = arguments_[1]->get_value(tuple, v2_value);
  if (rc != RC::SUCCESS) return rc;
  
  // 两个参数必须都是向量
  if (v1_value.attr_type() != AttrType::VECTORS || 
      v2_value.attr_type() != AttrType::VECTORS) {
    return RC::INVALID_ARGUMENT;
  }
  
  vector<float> v1 = v1_value.get_vector();
  vector<float> v2 = v2_value.get_vector();
  
  // 维度必须相同
  if (v1.size() != v2.size()) {
    return RC::INVALID_ARGUMENT;
  }
  
  float distance = 0.0f;
  switch (distance_type_) {
    case DistanceType::COSINE:
      distance = compute_cosine_distance(v1, v2);
      break;
    case DistanceType::EUCLIDEAN:
      distance = compute_euclidean_distance(v1, v2);
      break;
    case DistanceType::DOT:
      distance = compute_dot_product(v1, v2);
      break;
  }
  
  value.set_float(distance);
  return RC::SUCCESS;
}

RC DistanceExpr::try_get_value(Value &value) const
{
  Value v1_value, v2_value;
  
  RC rc = arguments_[0]->try_get_value(v1_value);
  if (rc != RC::SUCCESS) return rc;
  
  rc = arguments_[1]->try_get_value(v2_value);
  if (rc != RC::SUCCESS) return rc;
  
  if (v1_value.attr_type() != AttrType::VECTORS || 
      v2_value.attr_type() != AttrType::VECTORS) {
    return RC::INVALID_ARGUMENT;
  }
  
  vector<float> v1 = v1_value.get_vector();
  vector<float> v2 = v2_value.get_vector();
  
  if (v1.size() != v2.size()) {
    return RC::INVALID_ARGUMENT;
  }
  
  float distance = 0.0f;
  switch (distance_type_) {
    case DistanceType::COSINE:
      distance = compute_cosine_distance(v1, v2);
      break;
    case DistanceType::EUCLIDEAN:
      distance = compute_euclidean_distance(v1, v2);
      break;
    case DistanceType::DOT:
      distance = compute_dot_product(v1, v2);
      break;
  }
  
  value.set_float(distance);
  return RC::SUCCESS;
}

float DistanceExpr::compute_cosine_distance(const vector<float> &v1, 
                                            const vector<float> &v2) const
{
  float dot_product = 0.0f;
  float norm1 = 0.0f;
  float norm2 = 0.0f;
  
  for (size_t i = 0; i < v1.size(); i++) {
    dot_product += v1[i] * v2[i];
    norm1 += v1[i] * v1[i];
    norm2 += v2[i] * v2[i];
  }
  
  norm1 = std::sqrt(norm1);
  norm2 = std::sqrt(norm2);
  
  if (norm1 == 0.0f || norm2 == 0.0f) {
    return 1.0f; // 最大距离
  }
  
  float cosine_similarity = dot_product / (norm1 * norm2);
  return 1.0f - cosine_similarity; // 余弦距离 = 1 - 余弦相似度
}

float DistanceExpr::compute_euclidean_distance(const vector<float> &v1,
                                               const vector<float> &v2) const
{
  float sum = 0.0f;
  for (size_t i = 0; i < v1.size(); i++) {
    float diff = v1[i] - v2[i];
    sum += diff * diff;
  }
  return std::sqrt(sum);
}

float DistanceExpr::compute_dot_product(const vector<float> &v1,
                                       const vector<float> &v2) const
{
  float result = 0.0f;
  for (size_t i = 0; i < v1.size(); i++) {
    result += v1[i] * v2[i];
  }
  return result;
}
```

#### 3.3 更新 Expression 枚举

在 `src/observer/sql/expr/expression.h` 中添加：

```cpp
enum class ExprType
{
  NONE,
  STAR,
  UNBOUND_FIELD,
  UNBOUND_AGGREGATION,
  FIELD,
  VALUE,
  CAST,
  COMPARISON,
  CONJUNCTION,
  ARITHMETIC,
  AGGREGATION,
  FUNCTION,  // 新增：函数表达式
};
```

### 4. 语法解析支持函数调用

#### 4.1 在 lex_sql.l 中添加关键字

```lex
STRING_TO_VECTOR                        RETURN_TOKEN(STRING_TO_VECTOR);
VECTOR_TO_STRING                        RETURN_TOKEN(VECTOR_TO_STRING);
DISTANCE                                RETURN_TOKEN(DISTANCE);
VECTOR_DISTANCE                         RETURN_TOKEN(VECTOR_DISTANCE);  // 同义词
TO_VECTOR                               RETURN_TOKEN(TO_VECTOR);         // STRING_TO_VECTOR 同义词
FROM_VECTOR                             RETURN_TOKEN(FROM_VECTOR);       // VECTOR_TO_STRING 同义词
COSINE                                  RETURN_TOKEN(COSINE);
EUCLIDEAN                               RETURN_TOKEN(EUCLIDEAN);
DOT                                     RETURN_TOKEN(DOT_PRODUCT);
```

#### 4.2 在 yacc_sql.y 中添加语法规则

在 `%token` 部分添加：

```yacc
%token STRING_TO_VECTOR
%token VECTOR_TO_STRING
%token DISTANCE
%token VECTOR_DISTANCE  // DISTANCE 同义词
%token TO_VECTOR        // STRING_TO_VECTOR 同义词
%token FROM_VECTOR      // VECTOR_TO_STRING 同义词
%token COSINE
%token EUCLIDEAN
%token DOT_PRODUCT
```

在 expression 规则中添加函数调用：

```yacc
expression:
    /* 现有规则... */
    | STRING_TO_VECTOR LBRACE expression RBRACE {
      $$ = new StringToVectorExpr(unique_ptr<Expression>($3));
      $$->set_name(token_name(sql_string, &@$));
    }
    | TO_VECTOR LBRACE expression RBRACE {  // STRING_TO_VECTOR 同义词
      $$ = new StringToVectorExpr(unique_ptr<Expression>($3));
      $$->set_name(token_name(sql_string, &@$));
    }
    | VECTOR_TO_STRING LBRACE expression RBRACE {
      $$ = new VectorToStringExpr(unique_ptr<Expression>($3));
      $$->set_name(token_name(sql_string, &@$));
    }
    | FROM_VECTOR LBRACE expression RBRACE {  // VECTOR_TO_STRING 同义词
      $$ = new VectorToStringExpr(unique_ptr<Expression>($3));
      $$->set_name(token_name(sql_string, &@$));
    }
    | DISTANCE LBRACE expression COMMA expression COMMA SSS RBRACE {
      // 解析距离类型字符串
      DistanceExpr::DistanceType dist_type;
      string type_str = string($7 + 1, strlen($7) - 2); // 去掉引号
      
      if (type_str == "COSINE") {
        dist_type = DistanceExpr::DistanceType::COSINE;
      } else if (type_str == "EUCLIDEAN") {
        dist_type = DistanceExpr::DistanceType::EUCLIDEAN;
      } else if (type_str == "DOT") {
        dist_type = DistanceExpr::DistanceType::DOT;
      } else {
        // 错误处理
        delete $3;
        delete $5;
        YYERROR;
      }
      
      $$ = new DistanceExpr(unique_ptr<Expression>($3), 
                            unique_ptr<Expression>($5), 
                            dist_type);
      $$->set_name(token_name(sql_string, &@$));
    }
    | VECTOR_DISTANCE LBRACE expression COMMA expression COMMA SSS RBRACE {  // DISTANCE 同义词
      // 解析距离类型字符串
      DistanceExpr::DistanceType dist_type;
      string type_str = string($7 + 1, strlen($7) - 2); // 去掉引号
      
      if (type_str == "COSINE") {
        dist_type = DistanceExpr::DistanceType::COSINE;
      } else if (type_str == "EUCLIDEAN") {
        dist_type = DistanceExpr::DistanceType::EUCLIDEAN;
      } else if (type_str == "DOT") {
        dist_type = DistanceExpr::DistanceType::DOT;
      } else {
        // 错误处理
        delete $3;
        delete $5;
        YYERROR;
      }
      
      $$ = new DistanceExpr(unique_ptr<Expression>($3), 
                            unique_ptr<Expression>($5), 
                            dist_type);
      $$->set_name(token_name(sql_string, &@$));
    }
    ;
```

### 5. 存储层实现

#### 5.1 FieldMeta 更新

在 `src/observer/storage/field/field_meta.cpp` 中，确保支持向量类型的字段：

```cpp
RC FieldMeta::init(const char *name, AttrType attr_type, int attr_offset, 
                   int attr_len, bool visible, int field_id)
{
  // 现有代码...
  
  // 对于向量类型，attr_len 应该是维度信息
  // 实际存储大小 = sizeof(int32_t) + dimension * sizeof(float)
  if (attr_type == AttrType::VECTORS) {
    // attr_len 存储的是维度
    // 实际需要的字节数在这里计算
    int actual_size = sizeof(int32_t) + attr_len * sizeof(float);
    attr_len_ = actual_size;
  } else {
    attr_len_ = attr_len;
  }
  
  // 其他代码...
  return RC::SUCCESS;
}
```

#### 5.2 TableMeta 更新

在 `src/observer/storage/table/table_meta.cpp` 中处理向量类型字段：

```cpp
RC TableMeta::init_from_result(const char *name, 
                               span<const AttrInfoSqlNode> attributes,
                               const vector<string> &primary_keys,
                               StorageFormat storage_format,
                               AttrType type_context[])
{
  // 现有代码...
  
  for (size_t i = 0; i < attributes.size(); i++) {
    const AttrInfoSqlNode &attr_info = attributes[i];
    
    int field_len = attr_info.length;
    
    // 对于向量类型，length 是维度，需要计算实际字节数
    if (attr_info.type == AttrType::VECTORS) {
      field_len = sizeof(int32_t) + attr_info.length * sizeof(float);
    }
    
    // 创建字段元数据
    FieldMeta field_meta;
    RC rc = field_meta.init(attr_info.name.c_str(), 
                           attr_info.type, 
                           offset, 
                           field_len, 
                           true, 
                           i + sys_field_num_);
    
    // 其他代码...
  }
  
  return RC::SUCCESS;
}
```

#### 5.3 Record 数据格式

向量数据在记录中的存储：

```
| 字段1 | 字段2 (向量) | 字段3 | ...
         |
         +-- [维度(4字节)][元素1(4字节)][元素2(4字节)]...
```

### 6. 查询自动包装

为了实现 "查询向量列时自动用 VECTOR_TO_STRING 包裹" 的功能，需要在查询计划优化阶段处理。

#### 6.1 在 SelectStmt 中处理

在 `src/observer/sql/stmt/select_stmt.cpp` 中：

```cpp
RC SelectStmt::create(/* 参数... */)
{
  // 现有代码...
  
  // 处理 select 表达式列表
  for (auto &expr : expressions) {
    // 如果表达式是向量类型的字段，自动包装 VECTOR_TO_STRING
    if (expr->value_type() == AttrType::VECTORS && 
        expr->type() == ExprType::FIELD) {
      expr = make_unique<VectorToStringExpr>(std::move(expr));
    }
  }
  
  // 其他代码...
  return RC::SUCCESS;
}
```

### 7. 类型验证和约束

#### 7.1 CREATE TABLE 时验证

在创建表时，需要验证向量维度：

```cpp
// 在 CreateTableStmt::create() 中
for (const auto &attr : attributes) {
  if (attr.type == AttrType::VECTORS) {
    // 向量维度必须 > 0
    if (attr.length <= 0) {
      return RC::INVALID_ARGUMENT;
    }
  }
}
```

#### 7.2 INSERT 时验证

在插入数据时验证向量维度匹配：

```cpp
// 在 InsertStmt::create() 中
for (size_t i = 0; i < values.size(); i++) {
  const FieldMeta *field = table_meta.field(i);
  const Value &value = values[i];
  
  if (field->type() == AttrType::VECTORS) {
    // 验证维度是否匹配
    int expected_dim = field->len() / sizeof(float) - 1; // 减去维度字段
    int actual_dim = value.get_vector_dimension();
    
    if (actual_dim != expected_dim) {
      LOG_WARN("Vector dimension mismatch: expected %d, got %d", 
               expected_dim, actual_dim);
      return RC::INVALID_ARGUMENT;
    }
  }
}
```

### 8. CMakeLists.txt 更新

确保新文件被编译，在 `src/observer/sql/expr/CMakeLists.txt` 中添加：

```cmake
set(EXPR_SOURCES
    expression.cpp
    function_expression.cpp  # 新增
    # 其他文件...
)
```

### 9. 测试用例

#### 9.1 创建测试表

```sql
-- 使用指定维度
CREATE TABLE items (id int, embedding vector(3));

-- 使用默认维度（2048）
CREATE TABLE items_default (id int, embedding vector);

-- 错误示例：空括号会引发语法错误
-- CREATE TABLE wrong (id int, vec vector()); -- 语法错误
```

#### 9.2 插入测试数据

```sql
-- 标准格式
INSERT INTO items VALUES (1, STRING_TO_VECTOR('[1,2,3]'));

-- 使用科学记数法
INSERT INTO items VALUES (2, STRING_TO_VECTOR('[1.01231, 2.0123123, 3.0123123]'));

-- 使用 TO_VECTOR 同义词
INSERT INTO items VALUES (3, TO_VECTOR('[4.0, 5.0, 6.0]'));

-- 空白字符会被自动修剪
INSERT INTO items VALUES (4, STRING_TO_VECTOR('  [ 7 , 8 , 9 ]  '));
```

#### 9.3 查询测试

```sql
-- 基本查询（向量列自动转换为字符串）
SELECT id, embedding FROM items;

-- 显式使用函数
SELECT id, VECTOR_TO_STRING(embedding) AS vec_str FROM items;
SELECT id, FROM_VECTOR(embedding) AS vec_str FROM items;  -- 同义词

-- 计算距离
SELECT DISTANCE(STRING_TO_VECTOR("[1.01231, 2.0123123, 3.0123123]"), 
                STRING_TO_VECTOR("[1, 2, 3]"), "COSINE") AS cos_dist;

SELECT VECTOR_DISTANCE(embedding, STRING_TO_VECTOR('[1,2,3]'), 'EUCLIDEAN') AS euc_dist 
FROM items;

-- 组合查询
SELECT id, 
       VECTOR_TO_STRING(embedding) AS vec_str,
       DISTANCE(embedding, STRING_TO_VECTOR('[2.0, 3.0, 4.0]'), 'COSINE') AS cos_dist,
       DISTANCE(embedding, STRING_TO_VECTOR('[2.0, 3.0, 4.0]'), 'EUCLIDEAN') AS euc_dist,
       DISTANCE(embedding, STRING_TO_STRING('[2.0, 3.0, 4.0]'), 'DOT') AS dot_product
FROM items
WHERE id > 0;

-- 向量相等性比较（支持）
SELECT * FROM items WHERE embedding = STRING_TO_VECTOR('[1,2,3]');

-- 向量与其他类型比较（不支持，会报错）
-- SELECT * FROM items WHERE embedding > 5; -- 错误：不支持比较操作
```

### 10. 实现步骤总结

建议按以下顺序实现：

1. **第一阶段：基础类型支持**
   - 完善 `VectorType` 类
   - 扩展 `Value` 类支持向量
   - 更新 `FieldMeta` 和 `TableMeta`
   - 实现基本的向量存储和读取

2. **第二阶段：函数表达式**
   - 实现 `StringToVectorExpr`
   - 实现 `VectorToStringExpr`
   - 实现 `DistanceExpr`
   - 更新表达式类型枚举

3. **第三阶段：SQL 解析**
   - 添加词法 token
   - 添加语法规则
   - 测试基本的 SQL 解析

4. **第四阶段：集成和优化**
   - 集成到 SELECT 语句处理
   - 实现自动包装逻辑
   - 添加类型验证
   - 性能优化

5. **第五阶段：测试**
   - 单元测试
   - 集成测试
   - 边界条件测试

### 11. 注意事项

1. **内存管理**：向量数据使用动态分配，必须正确处理内存的分配和释放

2. **维度验证**：确保所有向量操作中维度匹配，维度不匹配会引发错误

3. **向量比较限制**：
   - VECTOR 只能与其他 VECTOR 进行相等性比较（= 和 !=）
   - 不支持其他比较操作（<, >, <=, >=）
   - 尝试进行不支持的比较会返回错误

4. **性能考虑**：向量距离计算可能比较耗时，考虑批量处理和缓存

5. **精度问题**：浮点数计算需要考虑精度误差，特别是距离计算

6. **字符串格式**：
   - 输入格式：`[1.0, 2.0, 3.0]`，方括号包围，逗号分隔
   - 支持十进制和科学记数法
   - 空白字符会被自动修剪
   - 输出格式使用科学记数法，保留5位小数

7. **函数同义词**：
   - `DISTANCE` = `VECTOR_DISTANCE`
   - `STRING_TO_VECTOR` = `TO_VECTOR`
   - `VECTOR_TO_STRING` = `FROM_VECTOR`

8. **格式兼容**：输出格式必须与 MySQL 向量扩展保持一致

### 12. 扩展功能（可选）

1. **向量索引**：实现基于向量的索引（如 IVF、HNSW）
2. **批量距离计算**：优化批量向量距离计算
3. **更多距离度量**：曼哈顿距离、切比雪夫距离等
4. **向量归一化**：提供归一化函数
5. **向量聚合函数**：AVG_VECTOR、SUM_VECTOR 等

## 参考资料

- MySQL Vector 扩展文档
- MiniOB 架构文档
- C++ STL vector 文档
- Flex & Bison 文档

## 附录：关键文件列表

**新增文件：**
- `src/observer/common/type/vector_data.h`
- `src/observer/sql/expr/function_expression.h`
- `src/observer/sql/expr/function_expression.cpp`

**需要修改的文件：**
- `src/observer/common/type/vector_type.h`
- `src/observer/common/type/vector_type.cpp`
- `src/observer/common/value.h`
- `src/observer/common/value.cpp`
- `src/observer/sql/expr/expression.h`
- `src/observer/sql/parser/lex_sql.l`
- `src/observer/sql/parser/yacc_sql.y`
- `src/observer/storage/field/field_meta.cpp`
- `src/observer/storage/table/table_meta.cpp`
- `src/observer/sql/stmt/select_stmt.cpp`
- `src/observer/sql/stmt/insert_stmt.cpp`
- `src/observer/sql/stmt/create_table_stmt.cpp`

---

**文档版本**：v1.1  
**创建日期**：2025-11-04  
**更新日期**：2025-11-04  
**作者**：GitHub Copilot  
**基于**：MiniOB Vector 类型规范
