#!/usr/bin/env bash
set -euo pipefail

# ============================================================
# 开源演示数据重建脚本 -- 清空 MySQL + Redis + ClickHouse 从种子重建
#
# 跨后端的全局一次性动作(所有后端共享同一套 MySQL/Redis/CH)，由上层(Jenkinsfile.demo)
# 在部署任何后端前调用一次，与具体后端解耦。各后端的 deploy.sh 只管自己的容器、不碰数据。
#
# 用法: bash reset_data.sh
# 依赖同目录文件(由 Jenkins 一起传到目标机):
#   - .env.reset       连接信息(DB_*/REDIS_*/CLICKHOUSE_*)，单一真值源
#   - init.sql         MySQL 种子
#   - clickhouse_ddl.sql  CH 建表 DDL(含 __DB__ 占位)
#
# 数据清空不可回滚(演示数据一次性)：任一步失败即非零退出，上层据此中止、不再部署后端。
# ============================================================

DIR="$(cd "$(dirname "$0")" && pwd)"
ENV_FILE="${DIR}/.env.reset"
INIT_SQL="${DIR}/init.sql"
CH_DDL="${DIR}/clickhouse_ddl.sql"
# CH 是 docker 容器(可能与其他项目共用实例)，多语句 DDL 须经 clickhouse-client --multiquery
CH_CONTAINER="${CH_CONTAINER:-clickhouse}"

echo "========================================"
echo " reset data (MySQL + Redis + ClickHouse)"
echo " time: $(date '+%Y-%m-%d %H:%M:%S')"
echo "========================================"

[ -f "$ENV_FILE" ] || { echo "ERROR: env file not found: $ENV_FILE"; exit 1; }
[ -f "$INIT_SQL" ] || { echo "ERROR: init.sql not found: $INIT_SQL"; exit 1; }

# 从 .env 读单个配置(去引号)
read_env() {
    grep -E "^$1=" "$ENV_FILE" | head -1 | cut -d= -f2- | tr -d '"' | tr -d "'"
}

# ==================== 1. MySQL (DROP 库内所有表 + 灌 init.sql) ====================
# 部署账号通常只有库内权限、无 DROP DATABASE，故 DROP 全部表(覆盖 init.sql 不含的历史孤儿表)再灌种子

echo "[1/3] reset MySQL..."
DB_HOST="$(read_env DB_HOST)"
DB_PORT="$(read_env DB_PORT)"
DB_USER="$(read_env DB_USER)"
DB_PASSWORD="$(read_env DB_PASSWORD)"
DB_DATABASE="$(read_env DB_DATABASE)"

export MYSQL_PWD="$DB_PASSWORD"
MYSQL_BASE="mysql -h${DB_HOST} -P${DB_PORT} -u${DB_USER} --default-character-set=utf8mb4"

# 项目无外键，FK 检查关闭后任意顺序可删
DROP_SQL="$($MYSQL_BASE -N -e "SELECT CONCAT('DROP TABLE IF EXISTS \`', table_name, '\`;') FROM information_schema.tables WHERE table_schema='${DB_DATABASE}';")"
if [ -n "$DROP_SQL" ]; then
    printf 'SET FOREIGN_KEY_CHECKS=0;\n%s\n' "$DROP_SQL" | $MYSQL_BASE "$DB_DATABASE"
fi
$MYSQL_BASE "$DB_DATABASE" < "$INIT_SQL"
echo "  MySQL reset done (db=${DB_DATABASE})"

# ==================== 2. Redis (FLUSHDB 当前库) ====================
# 运行态(并发计数/会话/worker 注册等)清空后从 MySQL 自愈重建

echo "[2/3] reset Redis..."
REDIS_HOST="$(read_env REDIS_HOST)"
REDIS_PORT="$(read_env REDIS_PORT)"
REDIS_PASSWORD="$(read_env REDIS_PASSWORD)"
REDIS_DB="$(read_env REDIS_DB)"
REDIS_DB="${REDIS_DB:-0}"
REDISCLI_AUTH="$REDIS_PASSWORD" redis-cli -h "$REDIS_HOST" -p "$REDIS_PORT" -n "$REDIS_DB" FLUSHDB
echo "  Redis reset done (db=${REDIS_DB})"

# ==================== 3. ClickHouse (DROP DATABASE + 重灌 DDL) ====================
# 与其他项目共用实例时只动自己那个库；.env 无 CH 配置或容器不存在则跳过(CH 弱依赖)

echo "[3/3] reset ClickHouse..."
CH_USER="$(read_env CLICKHOUSE_USER)"
CH_PASSWORD="$(read_env CLICKHOUSE_PASSWORD)"
CH_DATABASE="$(read_env CLICKHOUSE_DATABASE)"
if [ -n "$CH_DATABASE" ] && docker inspect "$CH_CONTAINER" &>/dev/null; then
    [ -f "$CH_DDL" ] || { echo "ERROR: clickhouse_ddl.sql not found: $CH_DDL"; exit 1; }
    CH_CLIENT="docker exec -i ${CH_CONTAINER} clickhouse-client --user ${CH_USER} --password ${CH_PASSWORD}"
    echo "DROP DATABASE IF EXISTS \`${CH_DATABASE}\`" | $CH_CLIENT
    sed "s/__DB__/${CH_DATABASE}/g" "$CH_DDL" | $CH_CLIENT --multiquery
    echo "  ClickHouse reset done (db=${CH_DATABASE})"
else
    echo "  ClickHouse skipped (no CLICKHOUSE_DATABASE in .env.reset or container '${CH_CONTAINER}' absent)"
fi

echo "========================================"
echo " reset data complete!"
echo "========================================"
