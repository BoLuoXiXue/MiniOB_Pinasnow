#!/bin/bash
# 测试脚本流程：编译代码、启动observer、运行.test文件，与.result文件进行比对
# 工作目录（编译产物及服务端启动目录）默认为 /tmp/miniob/，默认使用 Unix Socket 进行通信，默认运行所有测试用例，默认将日志输出到标准输出

# 1、运行指定的单个或多个测试用例，使用 --test-cases 参数，多个用例名用逗号','分隔。
# --test-cases=basic
# --test-cases=basic,join

# 2. 生成新的测试结果文件，当新增一个 'my_new_test.test' 文件后，使用此命令自动运行服务端生成对应的 'my_new_test.result' 文件，以供比对和修改
# --report-only

# 3. 调试和日志，使用 -d 参数。在此模式下，测试产生的数据和日志不会被自动清理。使用 --log 参数可以将日志输出到指定文件。 
# -d --log=/tmp/miniob/test_basic.log

# 4. 编译控制 --compile-rebuild: 删除旧的编译目录，重新进行构建，--compile-make-args: 向 make 命令传递参数，例如使用更多核心加快编译速度。--compile-cmake-args: 向 cmake 命令传递参数。
# --compile-rebuild --compile-make-args="-j8"

# 5. 网络配置，默认情使用 Unix Socket 进行通信。可以使用参数切换为 TCP 端口。
# 指定使用 TCP 端口 8888 进行测试
# --server-port=8888 --not-use-unix-socket

python3 miniob_test.py \
  --compile-make-args="-j6" \
  --test-cases=primary-aggregation-func,primary-expression,primary-group-by,primary-join-tables,primary-null,primary-order-by,primary-update,primary-unique,primary-date,primary-drop-table \
  -d \
  --report-only

  # python3 miniob_test.py \
  # --compile-rebuild \
  # --compile-make-args="-j6" \
  # --test-cases=primary-join-tables \
  # -d \
  # --report-only 