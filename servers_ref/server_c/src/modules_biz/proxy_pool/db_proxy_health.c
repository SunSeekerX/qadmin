// 代理健康检查 DB 层实现（db_proxy_health.h 落地）
// 逐字对齐 NestJS proxy_health.service.ts + server_go proxy_health_service.go
// 与 db.c 共用同一连接 + 锁（db_internal.h）；用户输入一律 db_escape 转义防注入
#include "modules_biz/proxy_pool/db_proxy_health.h"
#include "common/db_internal.h"
#include "common/log.h"

#include <mysql/mysql.h>
#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// 执行 SELECT（调用方持锁），失败打印返回 NULL
static MYSQL_RES *q(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_proxy_health", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT（调用方持锁），失败返回 -1，否则影响行数
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_proxy_health", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
    return -1;
  }
  return (int)mysql_affected_rows(c);
}

// UTC now "YYYY-MM-DD HH:MM:SS"
static void utc_now(char *out, int size) {
  time_t t = time(NULL);
  struct tm tmv;
  gmtime_r(&t, &tmv);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tmv);
}

static void cpy(char *dst, const char *src, int size) {
  if (!src) { dst[0] = '\0'; return; }
  snprintf(dst, size, "%s", src);
}

int db_proxy_health_list_enabled(proxy_health_row_t *out, int max) {
  db_lock();
  // status=1（启用），对齐 NestJS getEnabledProxyConfigs / Go status = ProxyStatusEnabled
  MYSQL_RES *res = q("SELECT id, name, url FROM biz_proxy WHERE status = 1 ORDER BY id ASC");
  int n = 0;
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && n < max) {
      out[n].id = row[0] ? atol(row[0]) : 0;
      cpy(out[n].name, row[1] ? row[1] : "", sizeof(out[n].name));
      cpy(out[n].url, row[2] ? row[2] : "", sizeof(out[n].url));
      n++;
    }
    mysql_free_result(res);
  }
  db_unlock();
  return n;
}

long db_proxy_health_count_enabled(void) {
  db_lock();
  MYSQL_RES *res = q("SELECT COUNT(*) FROM biz_proxy WHERE status = 1");
  long total = 0;
  if (res) {
    MYSQL_ROW r = mysql_fetch_row(res);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(res);
  }
  db_unlock();
  return total;
}

proxy_health_row_t db_proxy_health_get(long id, bool *found) {
  proxy_health_row_t row = { 0, "", "" };
  *found = false;
  db_lock();
  char sql[256];
  snprintf(sql, sizeof(sql), "SELECT id, name, url FROM biz_proxy WHERE id = %ld", id);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW r = mysql_fetch_row(res);
    if (r) {
      row.id = r[0] ? atol(r[0]) : 0;
      cpy(row.name, r[1] ? r[1] : "", sizeof(row.name));
      cpy(row.url, r[2] ? r[2] : "", sizeof(row.url));
      *found = true;
    }
    mysql_free_result(res);
  }
  db_unlock();
  return row;
}

bool db_proxy_health_get_cron_enabled(void) {
  db_lock();
  // 行缺失/字段缺失默认 true（对齐 NestJS DEFAULT_HEALTH_CONFIG.cronEnabled / Go HealthCheckConfig{CronEnabled:true}）
  bool enabled = true;
  MYSQL_RES *res = q("SELECT config_json FROM biz_proxy_config WHERE config_key = 'health_check' LIMIT 1");
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0]) {
      // config_json 是 DB JSON 列（系统边界，防损坏）
      cJSON *j = cJSON_Parse(row[0]);
      if (j) {
        cJSON *ce = cJSON_GetObjectItem(j, "cronEnabled");
        if (cJSON_IsBool(ce)) enabled = cJSON_IsTrue(ce);
        cJSON_Delete(j);
      }
    }
    mysql_free_result(res);
  }
  db_unlock();
  return enabled;
}

bool db_proxy_health_set_cron_enabled(bool cron_enabled) {
  char now[32];
  utc_now(now, sizeof(now));
  db_lock();
  char e_now[64] = "";
  db_escape(e_now, now);
  const char *cfg = cron_enabled ? "{\"cronEnabled\": true}" : "{\"cronEnabled\": false}";

  // 行是否存在
  MYSQL_RES *res = q("SELECT id FROM biz_proxy_config WHERE config_key = 'health_check' LIMIT 1");
  int exists = 0;
  if (res) {
    if (mysql_fetch_row(res)) exists = 1;
    mysql_free_result(res);
  }

  char sql[512];
  int aff;
  if (exists) {
    snprintf(sql, sizeof(sql),
      "UPDATE biz_proxy_config SET config_json = '%s', update_time = '%s' WHERE config_key = 'health_check'",
      cfg, e_now);
    aff = exec_sql(sql);
  } else {
    snprintf(sql, sizeof(sql),
      "INSERT INTO biz_proxy_config (config_key, config_value, description, config_json, create_by, update_by, remark, create_time, update_time) "
      "VALUES ('health_check', '', '健康检查配置', '%s', '', '', '', '%s', '%s')",
      cfg, e_now, e_now);
    aff = exec_sql(sql);
  }
  db_unlock();
  return aff >= 0;
}
