#!/bin/bash
# 每后端独立库灌种子：为并行测试隔离数据（各后端读自己的 qadmin_dev_<backend> 库 + 独立 Redis DB 索引）
# 在 mysql:8.0 工具容器内跑，连 dev 栈的 mysql 容器。用法：
#   docker compose -f server_data/dev_tools/dev_tools.compose.yml run --rm --entrypoint "bash /app/seed_isolated.sh" mysqlc
set -eo pipefail

source "$(dirname "$0")/_log.sh"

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

# 每后端一个独立库（nestjs 用主库 qadmin_dev，其余 qadmin_dev_<backend>）
DBS="qadmin_dev_py qadmin_dev_php qadmin_dev_java qadmin_dev_kotlin qadmin_dev_cs qadmin_dev_ruby qadmin_dev_swift qadmin_dev_c qadmin_dev_cpp"
# SEED_INCLUDE_MAIN=1 时把 nestjs 参考库 qadmin_dev 也重建（compare 用：参考端解析的种子 id 须与各隔离库一致，否则详情端点伪差异）
[ "$SEED_INCLUDE_MAIN" = "1" ] && DBS="qadmin_dev $DBS"

for DB in $DBS; do
  info "重建 $DB（DROP + CREATE + 灌 init.sql）..."
  mysql -h "$HOST" -uroot -e "DROP DATABASE IF EXISTS \`$DB\`; CREATE DATABASE \`$DB\` CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci;"
  mysql -h "$HOST" -uroot --default-character-set=utf8mb4 "$DB" < "$INIT_SQL"
  if grep -qiE '^[[:space:]]*(CREATE|ALTER|INSERT|UPDATE|DELETE|DROP)[[:space:]]' "$MIGRATE_SQL" 2>/dev/null; then
    mysql -h "$HOST" -uroot --default-character-set=utf8mb4 "$DB" < "$MIGRATE_SQL"
  fi
  ok "$DB 灌种完成"
done

# swift 专用 MySQL 用户：MySQLKit 对 caching_sha2_password(MySQL8 默认) + 空密码有冷启动握手 race，
# 间歇性 "Access denied ... using password: YES"。给 swift 建 mysql_native_password 空密码用户规避（其它后端驱动无此问题，仍用 root）。
info "创建 swift 专用 mysql_native_password 用户..."
mysql -h "$HOST" -uroot -e "CREATE USER IF NOT EXISTS 'swift'@'%' IDENTIFIED WITH mysql_native_password BY ''; GRANT ALL PRIVILEGES ON qadmin_dev_swift.* TO 'swift'@'%'; FLUSH PRIVILEGES;"
ok "swift 用户就绪"

ok "全部隔离库灌种完成。默认管理员 admin / admin123"
