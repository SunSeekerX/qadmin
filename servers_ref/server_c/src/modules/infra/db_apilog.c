// API 访问/错误日志 DB 层实现（db_apilog.h 落地）
// 逐字对齐 NestJS infra/api_log.service.ts + server_cpp ApiLogService.cc
// 与 db.c 共用同一连接 + 锁（db_internal.h）；用户输入一律 db_escape 转义防注入
#include "modules/infra/db_apilog.h"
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
    log_error("db_apilog", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT（调用方持锁），失败返回 -1，否则影响行数
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_apilog", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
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

// ========== 写入（热路径）==========

void db_apilog_add_access(long user_id, const char *method, const char *url, const char *params,
                          const char *ip, const char *ua, int status, int result_code,
                          const char *result_msg, long duration) {
  char now[32];
  utc_now(now, sizeof(now));
  db_lock();
  // 各串字段转义（params/url/ua 可能含引号）
  char e_now[64] = "";
  db_escape(e_now, now);
  char *e_method = db_escape_dup(method ? method : "");
  char *e_ip = db_escape_dup(ip ? ip : "");
  char *e_msg = db_escape_dup(result_msg ? result_msg : "");
  // url/ua/params 较长，单独堆缓冲
  size_t url_len = url ? strlen(url) : 0;
  size_t ua_len = ua ? strlen(ua) : 0;
  size_t params_len = params ? strlen(params) : 0;
  char *e_url = malloc(url_len * 2 + 1);
  char *e_ua = malloc(ua_len * 2 + 1);
  char *e_params = malloc(params_len * 2 + 1);
  if (!e_method || !e_ip || !e_msg || !e_url || !e_ua || !e_params) {
    db_unlock();
    free(e_method); free(e_ip); free(e_msg); free(e_url); free(e_ua); free(e_params);
    return;
  }
  db_escape(e_url, url ? url : "");
  db_escape(e_ua, ua ? ua : "");
  db_escape(e_params, params ? params : "");

  size_t cap = params_len * 2 + url_len * 2 + ua_len * 2 + 2048;
  char *sql = malloc(cap);
  snprintf(sql, cap,
    "INSERT INTO api_access_log (user_id, request_method, request_url, request_params, user_ip, "
    "user_agent, status, result_code, result_msg, duration, create_time) "
    "VALUES (%ld, '%s', '%s', '%s', '%s', '%s', %d, %d, '%s', %ld, '%s')",
    user_id, e_method, e_url, e_params, e_ip, e_ua, status, result_code, e_msg, duration, e_now);
  exec_sql(sql);
  db_unlock();
  free(e_method); free(e_ip); free(e_msg);
  free(e_url); free(e_ua); free(e_params); free(sql);
}

void db_apilog_add_error(long user_id, const char *method, const char *url, const char *params,
                         const char *ip, const char *ua, const char *exc_name,
                         const char *exc_message, const char *exc_stack) {
  char now[32];
  utc_now(now, sizeof(now));
  db_lock();
  char e_now[64] = "";
  db_escape(e_now, now);
  char *e_method = db_escape_dup(method ? method : "");
  char *e_ip = db_escape_dup(ip ? ip : "");
  char *e_name = db_escape_dup(exc_name ? exc_name : "");
  size_t url_len = url ? strlen(url) : 0;
  size_t ua_len = ua ? strlen(ua) : 0;
  size_t params_len = params ? strlen(params) : 0;
  size_t msg_len = exc_message ? strlen(exc_message) : 0;
  size_t stack_len = exc_stack ? strlen(exc_stack) : 0;
  char *e_url = malloc(url_len * 2 + 1);
  char *e_ua = malloc(ua_len * 2 + 1);
  char *e_params = malloc(params_len * 2 + 1);
  char *e_msg = malloc(msg_len * 2 + 1);
  char *e_stack = malloc(stack_len * 2 + 1);
  if (!e_method || !e_ip || !e_name || !e_url || !e_ua || !e_params || !e_msg || !e_stack) {
    db_unlock();
    free(e_method); free(e_ip); free(e_name);
    free(e_url); free(e_ua); free(e_params); free(e_msg); free(e_stack);
    return;
  }
  db_escape(e_url, url ? url : "");
  db_escape(e_ua, ua ? ua : "");
  db_escape(e_params, params ? params : "");
  db_escape(e_msg, exc_message ? exc_message : "");
  db_escape(e_stack, exc_stack ? exc_stack : "");

  size_t cap = (url_len + ua_len + params_len + msg_len + stack_len) * 2 + 2048;
  char *sql = malloc(cap);
  snprintf(sql, cap,
    "INSERT INTO api_error_log (user_id, request_method, request_url, request_params, user_ip, "
    "user_agent, exception_name, exception_message, exception_stack_trace, process_status, create_time) "
    "VALUES (%ld, '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '0', '%s')",
    user_id, e_method, e_url, e_params, e_ip, e_ua, e_name, e_msg, e_stack, e_now);
  exec_sql(sql);
  db_unlock();
  free(e_method); free(e_ip); free(e_name);
  free(e_url); free(e_ua); free(e_params); free(e_msg); free(e_stack); free(sql);
}

// ========== 查询 ==========

static cJSON *access_row(MYSQL_ROW row) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
  cJSON_AddNumberToObject(o, "userId", row[1] ? (double)atol(row[1]) : 0);
  cJSON_AddStringToObject(o, "requestMethod", row[2] ? row[2] : "");
  cJSON_AddStringToObject(o, "requestUrl", row[3] ? row[3] : "");
  cJSON_AddStringToObject(o, "requestParams", row[4] ? row[4] : "");
  cJSON_AddStringToObject(o, "userIp", row[5] ? row[5] : "");
  cJSON_AddStringToObject(o, "userAgent", row[6] ? row[6] : "");
  cJSON_AddNumberToObject(o, "status", row[7] ? (double)atol(row[7]) : 0);
  cJSON_AddNumberToObject(o, "resultCode", row[8] ? (double)atol(row[8]) : 0);
  cJSON_AddStringToObject(o, "resultMsg", row[9] ? row[9] : "");
  cJSON_AddNumberToObject(o, "duration", row[10] ? (double)atol(row[10]) : 0);
  cJSON_AddStringToObject(o, "createTime", row[11] ? row[11] : "");
  return o;
}

char *db_apilog_access_list_json(const char *request_url, long user_id, const char *begin_utc,
                                 const char *end_utc, int page_num, int page_size) {
  db_lock();
  char e_begin[64] = "", e_end[64] = "";
  char *e_url = NULL;
  if (request_url && request_url[0]) e_url = db_escape_dup(request_url);
  if (begin_utc && begin_utc[0]) db_escape(e_begin, begin_utc);
  if (end_utc && end_utc[0]) db_escape(e_end, end_utc);

  char where[1024];
  int wo = snprintf(where, sizeof(where), " WHERE 1=1");
  if (e_url) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND request_url LIKE '%%%s%%'", e_url); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  // userId 仅 truthy 时过滤（=0 不过滤，对齐 NestJS falsy 守卫）
  if (user_id != 0) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND user_id = %ld", user_id); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (e_begin[0]) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND create_time >= '%s'", e_begin); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (e_end[0]) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND create_time <= '%s'", e_end); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }

  char sql[2048];
  long total = 0;
  snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM api_access_log%s", where);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW r = mysql_fetch_row(res);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(res);
  }

  int so = snprintf(sql, sizeof(sql),
    "SELECT id, user_id, request_method, request_url, request_params, user_ip, user_agent, "
    "status, result_code, result_msg, duration, create_time FROM api_access_log%s ORDER BY id DESC", where);
  if (page_size > 0) {
    long skip = (long)(page_num > 0 ? page_num - 1 : 0) * page_size;
    snprintf(sql + so, sizeof(sql) - so, " LIMIT %ld, %d", skip, page_size);
  }
  cJSON *rows = cJSON_CreateArray();
  res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) cJSON_AddItemToArray(rows, access_row(row));
    mysql_free_result(res);
  }
  db_unlock();
  free(e_url);

  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "rows", rows);
  cJSON_AddNumberToObject(data, "total", (double)total);
  char *out = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  return out;
}

static cJSON *error_row(MYSQL_ROW row) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
  cJSON_AddNumberToObject(o, "userId", row[1] ? (double)atol(row[1]) : 0);
  cJSON_AddStringToObject(o, "requestMethod", row[2] ? row[2] : "");
  cJSON_AddStringToObject(o, "requestUrl", row[3] ? row[3] : "");
  cJSON_AddStringToObject(o, "requestParams", row[4] ? row[4] : "");
  cJSON_AddStringToObject(o, "userIp", row[5] ? row[5] : "");
  cJSON_AddStringToObject(o, "userAgent", row[6] ? row[6] : "");
  cJSON_AddStringToObject(o, "exceptionName", row[7] ? row[7] : "");
  cJSON_AddStringToObject(o, "exceptionMessage", row[8] ? row[8] : "");
  cJSON_AddStringToObject(o, "exceptionStackTrace", row[9] ? row[9] : "");
  cJSON_AddStringToObject(o, "processStatus", row[10] ? row[10] : "");
  cJSON_AddStringToObject(o, "createTime", row[11] ? row[11] : "");
  return o;
}

char *db_apilog_error_list_json(const char *request_url, const char *process_status,
                                int page_num, int page_size) {
  db_lock();
  const char *e_status = (process_status && strcmp(process_status, "1") == 0) ? "1"
                       : (process_status && strcmp(process_status, "2") == 0) ? "2"
                       : "";
  char *e_url = NULL;
  if (request_url && request_url[0]) e_url = db_escape_dup(request_url);

  char where[1024];
  int wo = snprintf(where, sizeof(where), " WHERE 1=1");
  if (e_url) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND request_url LIKE '%%%s%%'", e_url); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (e_status[0]) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND process_status = '%s'", e_status); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }

  char sql[2048];
  long total = 0;
  snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM api_error_log%s", where);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW r = mysql_fetch_row(res);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(res);
  }

  int so = snprintf(sql, sizeof(sql),
    "SELECT id, user_id, request_method, request_url, request_params, user_ip, user_agent, "
    "exception_name, exception_message, exception_stack_trace, process_status, create_time "
    "FROM api_error_log%s ORDER BY id DESC", where);
  if (page_size > 0) {
    long skip = (long)(page_num > 0 ? page_num - 1 : 0) * page_size;
    snprintf(sql + so, sizeof(sql) - so, " LIMIT %ld, %d", skip, page_size);
  }
  cJSON *rows = cJSON_CreateArray();
  res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) cJSON_AddItemToArray(rows, error_row(row));
    mysql_free_result(res);
  }
  db_unlock();
  free(e_url);

  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "rows", rows);
  cJSON_AddNumberToObject(data, "total", (double)total);
  char *out = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  return out;
}

db_result_t db_apilog_update_error_process(long id, const char *process_status) {
  db_result_t r = { false, 0, "" };
  db_lock();
  char sql[256];
  snprintf(sql, sizeof(sql), "SELECT id FROM api_error_log WHERE id = %ld", id);
  MYSQL_RES *res = q(sql);
  int found = 0;
  if (res) {
    if (mysql_fetch_row(res)) found = 1;
    mysql_free_result(res);
  }
  if (!found) {
    db_unlock();
    snprintf(r.err, sizeof(r.err), "错误日志不存在");
    return r;
  }
  const char *e_status = (process_status && strcmp(process_status, "1") == 0) ? "1"
                       : (process_status && strcmp(process_status, "2") == 0) ? "2"
                       : "";
  snprintf(sql, sizeof(sql), "UPDATE api_error_log SET process_status = '%s' WHERE id = %ld", e_status, id);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(r.err, sizeof(r.err), "更新失败"); return r; }
  r.ok = true;
  r.affected = aff;
  return r;
}

void db_apilog_clean_access(void) {
  db_lock();
  exec_sql("DELETE FROM api_access_log");
  db_unlock();
}

long db_apilog_clean_before(const char *table, const char *cutoff_utc) {
  // table 为内部常量表名（非用户输入），cutoff_utc 转义
  long total = 0;
  char e_cutoff[64] = "";
  for (;;) {
    db_lock();
    db_escape(e_cutoff, cutoff_utc ? cutoff_utc : "");
    char sql[256];
    snprintf(sql, sizeof(sql), "DELETE FROM %s WHERE create_time < '%s' LIMIT 1000", table, e_cutoff);
    int aff = exec_sql(sql);
    db_unlock();
    if (aff <= 0) break;
    total += aff;
    if (aff < 1000) break;
  }
  return total;
}
