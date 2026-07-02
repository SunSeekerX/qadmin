#!/bin/bash
# 在 redis:8 工具容器内跑：等 Redis 就绪 -> FLUSHALL
# 连 dev 栈的 redis 容器(容器名 redis, 网络 qadmin_dev_default)。被 compose.yml 的 redisc 服务调用。
# 多套后端共用此 Redis，运行态数据(并发计数/RPM/会话/worker 注册/验证码)清空后业务自愈、从 MySQL 重建。
set -eo pipefail

source "$(dirname "$0")/_log.sh"

HOST=redis

info "等待 Redis 就绪..."
for i in $(seq 1 30); do
  [ "$(redis-cli -h "$HOST" ping 2>/dev/null)" = "PONG" ] && break
  [ "$i" = 30 ] && { err "Redis 30s 内未就绪，放弃"; exit 1; }
  sleep 1
done

info "清空 Redis（FLUSHALL）..."
redis-cli -h "$HOST" FLUSHALL

ok "Redis 已清空，运行态数据将从 MySQL 自愈重建。"
