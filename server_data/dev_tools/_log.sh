#!/bin/bash
# qadmin dev_tools 共享着色助手：短脚本仅给 [dev] 前缀上色，不加时间戳
# (三个工具跑在官方镜像 mysql/redis/clickhouse 里，无统一 TZ，加时间戳会是 UTC 反而误导)
# 颜色只在 stdout 为 TTY 时启用，重定向到文件/管道时自动关闭，不落 ANSI 乱码

if [ -t 1 ]; then
  c_reset=$'\033[0m'; c_bold=$'\033[1m'
  c_green=$'\033[32m'; c_yellow=$'\033[33m'; c_red=$'\033[31m'; c_cyan=$'\033[36m'
else
  c_reset=''; c_bold=''; c_green=''; c_yellow=''; c_red=''; c_cyan=''
fi

# 进度（青）/ 成功（绿）/ 注意（黄）/ 失败（红，打到 stderr）；均保留原 [dev] 前缀语义
info() { echo "${c_cyan}[dev]${c_reset} $*"; }
ok()   { echo "${c_green}[dev]${c_reset} $*"; }
warn() { echo "${c_yellow}[dev]${c_reset} $*"; }
err()  { echo "${c_red}${c_bold}[dev]${c_reset} ${c_red}$*${c_reset}" >&2; }
