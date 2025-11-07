/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#pragma once

#include <cstdint>
#include <cstring>

/**
 * @brief 向量数据存储格式
 * @details 向量在内存中的存储格式设计
 * 
 * 存储布局说明：
 * - 前4字节：存储向量维度（int32_t）
 * - 后续字节：连续存储所有浮点数元素（每个4字节）
 * 
 * 例如：VECTOR(3) 需要 4 + 3×4 = 16 字节
 * 最大向量：VECTOR(16383) 需要 4 + 16383×4 = 65540 字节
 */
struct VectorData
{
  int32_t dimension;      ///< 向量维度
  float   data[0];        ///< 柔性数组，实际存储向量元素
};

/**
 * @brief 计算向量数据所需的字节数
 * @param dimension 向量维度
 * @return 所需的字节数
 */
inline size_t vector_data_size(int dimension)
{
  return sizeof(int32_t) + dimension * sizeof(float);
}

/**
 * @brief 向量长度限制
 */
constexpr int DEFAULT_VECTOR_DIMENSION = 2048;   ///< 默认维度
constexpr int MAX_VECTOR_DIMENSION     = 16383;  ///< 最大维度
constexpr int MIN_VECTOR_DIMENSION     = 1;      ///< 最小维度
