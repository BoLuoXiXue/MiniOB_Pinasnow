#!/bin/bash

# Unset SOCKS proxy environment variables
unset ALL_PROXY
unset all_proxy

# 在启动 Langflow 前执行
cd /miniob-2025
set -a  # 自动导出所有变量
source .env
set +a

uv run langflow run
