#!/bin/bash
set -x
# 配置系统，程序崩溃时生成核心转储文件 core dump file，即程序崩溃时的内存状态快照
function init_coredump_settings()
{
  sudo mkdir -p /corefile
  sudo chmod 777 /corefile
  # 解除对核心转储文件大小的限制
  sudo ulimit -c unlimited

  # 这两个配置在容器中不生效，需要在宿主机上配置
  # 修改内核参数，设置核心转储文件名格式
  sudo sysctl -w kernel.core_uses_pid=1
  sudo sysctl -w kernel.core_pattern=/corefile/core.%p
}

function is_mysql_server_up()
{
  # 测试与服务器的连接
  mysqladmin ping
  # $? 是上一条命令的返回值，0表示成功，非0表示失败
  return $?
}

function start_mysql_server()
{
  is_mysql_server_up
  ret=$?
  if [ $ret -eq 0 ];
  then
    echo "mysql server started"
  else
    # 初始化多次会报错，但是不会覆盖
    # 初始化 MySQL 数据库，创建一个没有设置 root 密码的空数据库
    sudo mysqld --initialize-insecure
    # 启动 MySQL 服务器，--user 指定以哪个用户运行 mysqld 进程，并将其放到后台运行。nohup 确保即使用户退出终端，进程也不会被终止
    sudo nohup mysqld --user=root &
    # sleep 一段时间。因为使用脚本执行命令时，上一行命令可能还没有就绪
    sleep 10
    is_mysql_server_up
    ret=$?
    echo "mysql server start done. ret =" $ret

  fi
  return $ret
}

function main()
{
  init_coredump_settings
  start_mysql_server
}

main
