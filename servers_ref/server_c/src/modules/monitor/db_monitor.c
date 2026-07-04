// monitor dashboard / resource 查询实现（db_monitor.h 声明的落地）
// 与 db.c 共用同一 MySQL 连接 + 锁；逐字对齐 NestJS mon_dashboard.service.ts +
// mon_resource_monitor.service.ts；进程恒 UTC，时间显式写入
#include "modules/monitor/db_monitor.h"
#include "common/db_internal.h"
#include "common/log.h"

#include <mysql/mysql.h>
#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// 执行 SELECT/SHOW，返回结果集（调用方 mysql_free_result）。失败打印并返回 NULL。调用方持锁
static MYSQL_RES *q(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_monitor", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，返回受影响行数；失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_monitor", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
    return -1;
  }
  return (int)mysql_affected_rows(c);
}

// UTC now "YYYY-MM-DD HH:MM:SS"（进程恒 UTC）
static void utc_now(char *out, int size) {
  time_t t = time(NULL);
  struct tm tmv;
  gmtime_r(&t, &tmv);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tmv);
}

// 取单行 SHOW STATUS/VARIABLES LIKE 的 Value 列（第 2 列）。调用方持锁。缺失返回 0
static long show_value(const char *sql) {
  long v = 0;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[1]) v = atol(row[1]);
    mysql_free_result(res);
  }
  return v;
}

char *db_monitor_mysql_status_json(void) {
  db_lock();
  // 版本
  char version[128] = "Unknown";
  MYSQL_RES *vres = q("SELECT VERSION()");
  if (vres) {
    MYSQL_ROW row = mysql_fetch_row(vres);
    if (row && row[0]) snprintf(version, sizeof(version), "%s", row[0]);
    mysql_free_result(vres);
  }

  long uptime = show_value("SHOW STATUS LIKE 'Uptime'");
  long connections = show_value("SHOW STATUS LIKE 'Threads_connected'");
  long max_conn = show_value("SHOW VARIABLES LIKE 'max_connections'");
  long threads_running = show_value("SHOW STATUS LIKE 'Threads_running'");
  long queries = show_value("SHOW STATUS LIKE 'Questions'");
  long slow_queries = show_value("SHOW STATUS LIKE 'Slow_queries'");

  long table_count = 0;
  MYSQL_RES *tres = q("SELECT COUNT(*) FROM information_schema.tables WHERE table_schema = DATABASE()");
  if (tres) {
    MYSQL_ROW row = mysql_fetch_row(tres);
    if (row && row[0]) table_count = atol(row[0]);
    mysql_free_result(tres);
  }
  db_unlock();

  long days = uptime / 86400;
  long hours = (uptime % 86400) / 3600;
  long minutes = (uptime % 3600) / 60;
  char uptime_str[64];
  snprintf(uptime_str, sizeof(uptime_str), "%ld天%ld小时%ld分钟", days, hours, minutes);

  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "version", version);
  cJSON_AddStringToObject(o, "uptime", uptime_str);
  cJSON_AddNumberToObject(o, "uptimeSeconds", (double)uptime);
  cJSON_AddNumberToObject(o, "connections", (double)connections);
  cJSON_AddNumberToObject(o, "maxConnections", (double)max_conn);
  cJSON_AddNumberToObject(o, "threadsRunning", (double)threads_running);
  cJSON_AddNumberToObject(o, "queries", (double)queries);
  cJSON_AddNumberToObject(o, "slowQueries", (double)slow_queries);
  cJSON_AddNumberToObject(o, "tableCount", (double)table_count);
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

// SHOW TABLE STATUS 列序随版本变化，按列名定位下标（调用方持锁）
static int field_index(MYSQL_RES *res, const char *name) {
  unsigned int n = mysql_num_fields(res);
  MYSQL_FIELD *fields = mysql_fetch_fields(res);
  for (unsigned int i = 0; i < n; i++) {
    if (fields[i].name && strcmp(fields[i].name, name) == 0) return (int)i;
  }
  return -1;
}

db_result_t db_monitor_collect_table_sizes(void) {
  db_result_t out = { 0 };
  char now[32];
  utc_now(now, sizeof(now));

  db_lock();
  MYSQL_RES *res = q("SHOW TABLE STATUS");
  if (!res) {
    snprintf(out.err, sizeof(out.err), "SHOW TABLE STATUS 失败");
    db_unlock();
    return out;
  }
  int i_name = field_index(res, "Name");
  int i_rows = field_index(res, "Rows");
  int i_data = field_index(res, "Data_length");
  int i_index = field_index(res, "Index_length");

  // 批量 INSERT（一条多值；表数量远小于 1000，无需分片）
  // VALUES 段动态拼接，转义表名防注入
  size_t cap = 4096;
  char *sql = malloc(cap);
  int off = snprintf(sql, cap, "INSERT INTO sys_table_size_snapshot "
                     "(snapshot_at, table_name, table_rows, data_size_mb, index_size_mb) VALUES ");
  int count = 0;
  MYSQL_ROW row;
  char name_e[512];
  while ((row = mysql_fetch_row(res)) != NULL) {
    const char *name = (i_name >= 0 && row[i_name]) ? row[i_name] : "";
    long rows = (i_rows >= 0 && row[i_rows]) ? atol(row[i_rows]) : 0;
    double data_len = (i_data >= 0 && row[i_data]) ? atof(row[i_data]) : 0;
    double index_len = (i_index >= 0 && row[i_index]) ? atof(row[i_index]) : 0;
    db_escape(name_e, name);

    char val[1024];
    int vlen = snprintf(val, sizeof(val), "%s('%s','%s',%ld,%.2f,%.2f)",
                        count ? "," : "", now, name_e, rows,
                        data_len / 1024 / 1024, index_len / 1024 / 1024);
    if ((size_t)(off + vlen + 1) > cap) {
      cap = (size_t)(off + vlen + 1) * 2;
      sql = realloc(sql, cap);
    }
    memcpy(sql + off, val, vlen + 1);
    off += vlen;
    count++;
  }
  mysql_free_result(res);

  if (count > 0) {
    if (exec_sql(sql) < 0) {
      snprintf(out.err, sizeof(out.err), "写表大小快照失败");
      free(sql);
      db_unlock();
      return out;
    }
  }
  free(sql);

  // 清理 30 天前快照
  char del[256];
  snprintf(del, sizeof(del),
           "DELETE FROM sys_table_size_snapshot WHERE snapshot_at < (UTC_TIMESTAMP() - INTERVAL 30 DAY)");
  exec_sql(del);
  db_unlock();

  out.ok = true;
  out.affected = count;
  return out;
}

char *db_monitor_latest_table_sizes_json(void) {
  db_lock();
  // 最新快照时间
  char max_at[40] = "";
  MYSQL_RES *mres = q("SELECT MAX(snapshot_at) FROM sys_table_size_snapshot");
  if (mres) {
    MYSQL_ROW row = mysql_fetch_row(mres);
    if (row && row[0]) snprintf(max_at, sizeof(max_at), "%s", row[0]);
    mysql_free_result(mres);
  }

  cJSON *arr = cJSON_CreateArray();
  if (max_at[0]) {
    char esc[80];
    db_escape(esc, max_at);
    char sql[512];
    snprintf(sql, sizeof(sql),
      "SELECT id, snapshot_at, table_name, table_rows, data_size_mb, index_size_mb "
      "FROM sys_table_size_snapshot WHERE snapshot_at='%s' "
      "ORDER BY data_size_mb DESC, table_name ASC", esc);
    MYSQL_RES *res = q(sql);
    if (res) {
      MYSQL_ROW row;
      while ((row = mysql_fetch_row(res)) != NULL) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
        cJSON_AddStringToObject(o, "snapshotAt", row[1] ? row[1] : "");
        cJSON_AddStringToObject(o, "tableName", row[2] ? row[2] : "");
        cJSON_AddStringToObject(o, "tableRows", row[3] ? row[3] : "0");
        cJSON_AddStringToObject(o, "dataSizeMb", row[4] ? row[4] : "0.00");
        cJSON_AddStringToObject(o, "indexSizeMb", row[5] ? row[5] : "0.00");
        cJSON_AddItemToArray(arr, o);
      }
      mysql_free_result(res);
    }
  }
  db_unlock();

  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

char *db_monitor_table_size_trend_json(const char *table_name, int days) {
  if (days < 1) days = 7;
  cJSON *arr = cJSON_CreateArray();
  db_lock();
  char *esc = db_escape_dup(table_name ? table_name : "");
  if (!esc) {
    db_unlock();
    char *out = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    return out;
  }
  char sql[768];
  snprintf(sql, sizeof(sql),
    "SELECT id, snapshot_at, table_name, table_rows, data_size_mb, index_size_mb "
    "FROM sys_table_size_snapshot "
    "WHERE table_name='%s' AND snapshot_at > (UTC_TIMESTAMP() - INTERVAL %d DAY) "
    "ORDER BY snapshot_at ASC", esc, days);
  free(esc);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "snapshotAt", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "tableName", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "tableRows", row[3] ? row[3] : "0");
      cJSON_AddStringToObject(o, "dataSizeMb", row[4] ? row[4] : "0.00");
      cJSON_AddStringToObject(o, "indexSizeMb", row[5] ? row[5] : "0.00");
      cJSON_AddItemToArray(arr, o);
    }
    mysql_free_result(res);
  }
  db_unlock();

  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}
