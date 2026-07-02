#!/bin/bash
# 在 mysql:8.0 工具容器内跑：等 MySQL 就绪 -> DROP 重建 qadmin_dev -> 灌 init.sql + migrate_pending
# 连 dev 栈的 mysql 容器(容器名 mysql, 网络 qadmin_dev_default)。被 compose.yml 的 mysqlc 服务调用。
set -eo pipefail

source "$(dirname "$0")/_log.sh"

DB=qadmin_dev
HOST=mysql
INIT_SQL=/repo/server_data/shared/mysql/init.sql
MIGRATE_SQL=/repo/server/scripts/sql/migrate_pending.sql

test -f "$INIT_SQL" || { err "找不到种子文件 $INIT_SQL"; exit 1; }

info "等待 MySQL 就绪..."
for i in $(seq 1 60); do
  mysqladmin ping -h "$HOST" -uroot --silent >/dev/null 2>&1 && break
  [ "$i" = 60 ] && { err "MySQL 60s 内未就绪，放弃"; exit 1; }
  sleep 1
done

info "重建数据库 $DB（DROP + CREATE，确定性干净种子态）..."
mysql -h "$HOST" -uroot -e "DROP DATABASE IF EXISTS \`$DB\`; CREATE DATABASE \`$DB\` CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci;"

info "导入 init.sql ..."
mysql -h "$HOST" -uroot --default-character-set=utf8mb4 "$DB" < "$INIT_SQL"

# migrate_pending 含实际建表/数据语句才导（空壳只有注释 + SET NAMES 时跳过）
if grep -qiE '^[[:space:]]*(CREATE|ALTER|INSERT|UPDATE|DELETE|DROP)[[:space:]]' "$MIGRATE_SQL" 2>/dev/null; then
  info "导入 migrate_pending.sql ..."
  mysql -h "$HOST" -uroot --default-character-set=utf8mb4 "$DB" < "$MIGRATE_SQL"
fi

ok "种子导入完成。默认管理员 admin / admin123"
