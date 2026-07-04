// 诊断 Key 持久化实现（db_diag.h 落地）
// 与 db.c 共用同一连接 + 锁（db_internal.h）；config_key 为程序常量，cu_by 走 db_escape 防注入
#include "modules/monitor/db_diag.h"
#include "common/db_internal.h"
#include "common/log.h"

#include <mysql/mysql.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define DIAG_KEY_CONFIG "mon_diag_api_key"

// 执行 SELECT，返回结果集（调用方 mysql_free_result）。失败返回 NULL。调用方持锁
static MYSQL_RES *q(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_diag", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，成功返回受影响行数，失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_diag", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
    return -1;
  }
  return (int)mysql_affected_rows(c);
}

// UTC now 字符串（进程 TZ=UTC，见 env_load）
static void utc_now(char *out, int size) {
  time_t t = time(NULL);
  struct tm tmv;
  gmtime_r(&t, &tmv);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tmv);
}

char *db_diag_get_key(char *out, int out_size) {
  out[0] = '\0';
  db_lock();
  MYSQL_RES *res = q("SELECT config_value FROM sys_config WHERE config_key='" DIAG_KEY_CONFIG "' LIMIT 1");
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0]) snprintf(out, out_size, "%s", row[0]);
    mysql_free_result(res);
  }
  db_unlock();
  return out;
}

bool db_diag_set_key(const char *key, const char *cu_by) {
  db_lock();
  char *key_esc = db_escape_dup(key ? key : "");
  char *by_esc = db_escape_dup(cu_by ? cu_by : "");
  if (!key_esc || !by_esc) {
    free(key_esc);
    free(by_esc);
    db_unlock();
    return false;
  }
  char now[32];
  utc_now(now, sizeof(now));

  // 是否已存在
  bool exists = false;
  MYSQL_RES *res = q("SELECT 1 FROM sys_config WHERE config_key='" DIAG_KEY_CONFIG "' LIMIT 1");
  if (res) {
    if (mysql_fetch_row(res)) exists = true;
    mysql_free_result(res);
  }

  char sql[1024];
  if (exists) {
    snprintf(sql, sizeof(sql),
      "UPDATE sys_config SET config_value='%s', update_by='%s', update_time='%s' "
      "WHERE config_key='" DIAG_KEY_CONFIG "'",
      key_esc, by_esc, now);
  } else {
    snprintf(sql, sizeof(sql),
      "INSERT INTO sys_config (config_name, config_key, config_value, config_type, remark, "
      "create_by, update_by, create_time, update_time) VALUES "
      "('AI 诊断接口访问 Key', '" DIAG_KEY_CONFIG "', '%s', 'N', "
      "'持有者可免登录访问 /api/monitor/diag/*', '%s', '%s', '%s', '%s')",
      key_esc, by_esc, by_esc, now, now);
  }
  bool ok = exec_sql(sql) >= 0;
  free(key_esc);
  free(by_esc);
  db_unlock();
  return ok;
}
