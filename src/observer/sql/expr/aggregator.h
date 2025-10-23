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
// Created by Wangyunlai on 2024/05/29.
//

#pragma once

#include "common/value.h"
#include "common/sys/rc.h"

class Aggregator
{
public:
  virtual ~Aggregator() = default;

  virtual RC accumulate(const Value &value) = 0;
  virtual RC evaluate(Value &result)        = 0;

protected:
  Value value_;
};

class SumAggregator : public Aggregator
{
public:
  RC accumulate(const Value &value) override;
  RC evaluate(Value &result) override;
};

// 注意，其他聚合函数的实现需要参照 SumAggregator，对 null 值进行正确处理。有问题联系菠萝。
// 为了设计的完整性，我们在此处添加其他聚合器的声明。
// 它们的具体实现可以遵循 SumAggregator 的模式。

// class CountAggregator : public Aggregator
// {
// public:
//   RC accumulate(const Value &value) override;
//   RC evaluate(Value &result) override;
// };

// class AvgAggregator : public Aggregator
// {
// public:
//   RC accumulate(const Value &value) override;
//   RC evaluate(Value &result) override;
// private:
//   int count_ = 0; // 平均值需要额外记录数量
// };

// class MaxAggregator : public Aggregator
// {
// public:
//   RC accumulate(const Value &value) override;
//   RC evaluate(Value &result) override;
// };

// class MinAggregator : public Aggregator
// {
// public:
//   RC accumulate(const Value &value) override;
//   RC evaluate(Value &result) override;
// };
