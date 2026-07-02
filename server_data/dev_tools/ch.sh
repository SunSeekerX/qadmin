#!/bin/bash
# 在 clickhouse-server 工具容器内跑：等 ClickHouse 就绪 -> 把 DDL 里的 __DB__ 替换为 qadmin_dev 后加载
# 连 dev 栈的 clickhouse 容器(容器名 clickhouse, 网络 qadmin_dev_default)。被 compose.yml 的 chc 服务调用。
# 本地只建/只动 qadmin_dev，不碰 qadmin（DDL 已改为按库名占位，dev 替 qadmin_dev、prod 替 qadmin）。
# 无参 = 建表(CREATE IF NOT EXISTS，保留数据)；传 reset = 先 DROP qadmin_dev 再重建空表(刷新到当前 schema)。
# ClickHouse 弱依赖、仅分析用。
set -eo pipefail

source "$(dirname "$0")/_log.sh"

HOST=clickhouse
PASSWORD=root   # 与 server_data/dev_tools/dev_env.compose.yml 的 CLICKHOUSE_PASSWORD 一致
DB=qadmin_dev
DDL=/repo/server_data/shared/clickhouse/clickhouse_ddl.sql

test -f "$DDL" || { err "找不到 ClickHouse DDL $DDL"; exit 1; }

info "等待 ClickHouse 就绪..."
for i in $(seq 1 60); do
  clickhouse-client -h "$HOST" --password "$PASSWORD" -q "SELECT 1" >/dev/null 2>&1 && break
  [ "$i" = 60 ] && { err "ClickHouse 60s 内未就绪，放弃"; exit 1; }
  sleep 1
done

# reset：DROP 开发库，后面重载 DDL 会按当前定义重建空表（dev 表独立定义，直接刷到最新 schema）
if [ "${1:-}" = "reset" ]; then
  info "清空 ClickHouse 开发库 $DB（DROP，随后按 DDL 重建空表）..."
  clickhouse-client -h "$HOST" --password "$PASSWORD" -q "DROP DATABASE IF EXISTS $DB"
fi

info "加载 clickhouse_ddl.sql（__DB__ -> $DB）..."
sed "s/__DB__/$DB/g" "$DDL" | clickhouse-client -h "$HOST" --password "$PASSWORD" --multiquery

ok "ClickHouse 就绪（${1:-load} 模式，仅 $DB）。"
