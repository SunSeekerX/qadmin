// sys_ui_pref 偏好读写 + sys_config 取值（ui_pref / i18n 模块用）
// 列名/逻辑逐字对齐 NestJS sys_ui_pref.service.ts + sys_config.service.ts
// 偏好按位置 key 记忆，读-改-写整张 pagination JSON；用户输入一律 db_escape 转义
#include "modules/system/db_uipref.h"
#include "common/db_internal.h"
#include "common/log.h"

#include <mysql/mysql.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// 执行查询返回结果集（调用方 mysql_free_result）。失败打印并返回 NULL。调用方持锁
static MYSQL_RES *up_query(const char *sql) {
  MYSQL *conn = db_conn();
  if (mysql_query(conn, sql) != 0) {
    log_error("db_uipref", "查询失败: %s\nSQL: %s", mysql_error(conn), sql);
    return NULL;
  }
  return mysql_store_result(conn);
}

// 执行写 SQL，成功返回 true。调用方持锁
static bool up_exec(const char *sql) {
  MYSQL *conn = db_conn();
  if (mysql_query(conn, sql) != 0) {
    log_error("db_uipref", "写入失败: %s\nSQL: %s", mysql_error(conn), sql);
    return false;
  }
  return true;
}

// UTC now "YYYY-MM-DD HH:MM:SS"（进程恒 UTC，对齐时间显式写入约定）
static void utc_now(char *out, int size) {
  time_t t = time(NULL);
  struct tm tm_utc;
  gmtime_r(&t, &tm_utc);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tm_utc);
}

char *db_uipref_get_pagination(long user_id) {
  char sql[256];
  snprintf(sql, sizeof(sql), "SELECT pagination FROM sys_ui_pref WHERE user_id=%ld LIMIT 1", user_id);

  db_lock();
  char *result = NULL;
  MYSQL_RES *res = up_query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    // 验证是合法 JSON 对象（系统边界：DB JSON 列防御性解析），否则回 "{}"
    if (row && row[0] && row[0][0]) {
      cJSON *parsed = cJSON_Parse(row[0]);
      if (cJSON_IsObject(parsed)) result = strdup(row[0]);
      cJSON_Delete(parsed);
    }
    mysql_free_result(res);
  }
  db_unlock();
  return result ? result : strdup("{}");
}

bool db_uipref_set_pagination(long user_id, const char *key, long size) {
  char now[32];
  utc_now(now, sizeof(now));

  db_lock();
  // 先查现有映射
  char qsql[256];
  snprintf(qsql, sizeof(qsql), "SELECT id, pagination FROM sys_ui_pref WHERE user_id=%ld LIMIT 1", user_id);
  MYSQL_RES *res = up_query(qsql);
  long row_id = 0;
  cJSON *map = NULL;
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0]) {
      row_id = atol(row[0]);
      if (row[1] && row[1][0]) map = cJSON_Parse(row[1]);
    }
    mysql_free_result(res);
  }
  if (!cJSON_IsObject(map)) {
    cJSON_Delete(map);
    map = cJSON_CreateObject();
  }

  // 更新/插入位置选择（key 作为 JSON key，JSON 序列化自带转义）
  cJSON_DeleteItemFromObject(map, key);
  cJSON_AddNumberToObject(map, key, (double)size);
  char *map_str = cJSON_PrintUnformatted(map);
  cJSON_Delete(map);

  // 转义序列化后的 JSON 串再入库
  char e_map[8192];
  db_escape(e_map, map_str);
  free(map_str);

  char wsql[8800];
  bool ok;
  if (row_id) {
    snprintf(wsql, sizeof(wsql),
      "UPDATE sys_ui_pref SET pagination='%s', update_time='%s' WHERE id=%ld",
      e_map, now, row_id);
    ok = up_exec(wsql);
  } else {
    snprintf(wsql, sizeof(wsql),
      "INSERT INTO sys_ui_pref (user_id, pagination, create_time, update_time) VALUES (%ld, '%s', '%s', '%s')",
      user_id, e_map, now, now);
    ok = up_exec(wsql);
  }
  db_unlock();
  return ok;
}

char *db_config_value(const char *config_key) {
  char e_key[256];
  db_lock();
  db_escape(e_key, config_key ? config_key : "");
  char sql[512];
  snprintf(sql, sizeof(sql), "SELECT config_value FROM sys_config WHERE config_key='%s' LIMIT 1", e_key);
  char *result = NULL;
  MYSQL_RES *res = up_query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0]) result = strdup(row[0]);
    mysql_free_result(res);
  }
  db_unlock();
  return result;
}
