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
#
# [人工决策-2026-08-07 12:08:45] 单实例互斥(flock)：本脚本 DROP TABLE / FLUSHDB / DROP DATABASE
# 全是破坏性且不可回滚的操作，两份并发跑会互相打断(一份灌 init.sql 时另一份正在 DROP，
# 结果是残缺的库)。触发场景不只 Jenkins 超时重试——手动重跑、两个 job 并发都会。
# 故此处直接拒绝而非排队等待：抢不到锁说明已有一份在跑，第二份应当失败让人去看，
# 排队等待只会让两次破坏性重置依次执行，达不到防护目的。
# ============================================================

DIR="$(cd "$(dirname "$0")" && pwd)"

# 自举 flock：未持锁时用 flock 重入自身(-n 非阻塞，抢不到立即失败)
# RESET_LOCKED 防止无限递归；flock 缺失时告警继续(不因缺工具阻断发布，但失去并发保护)
# 注意不能写成 `exec flock ... || {报错}`：exec 成功即替换本进程，|| 分支永远执行不到，
# 抢不到锁时的提示会丢失。故先用子进程探锁拿到退出码，确认能抢再 exec。
LOCK_FILE="/var/lock/qadmin_reset_data.lock"
if [ -z "${RESET_LOCKED:-}" ]; then
    if command -v flock &> /dev/null; then
        # fd 9 上探锁：抢得到立刻释放(子 shell 退出)，抢不到则 exit 1 走下面的报错分支
        if ! ( flock -n 9 ) 9>"$LOCK_FILE"; then
            echo "ERROR: 另一个 reset_data.sh 正在运行(锁: $LOCK_FILE)，拒绝并发执行"
            echo "  数据重置不可回滚，并发会产生残缺的库。请确认上一次是否仍在跑，或已异常中断。"
            exit 1
        fi
        export RESET_LOCKED=1
        exec flock -n "$LOCK_FILE" "$0" "$@"
    else
        echo "WARN: flock 未安装，跳过并发保护(并发执行会导致数据残缺)"
    fi
fi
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
