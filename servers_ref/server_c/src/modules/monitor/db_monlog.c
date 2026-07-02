// 监控审计日志查询实现（db_monlog.h 声明的落地）
// 列名/逻辑逐字对齐 NestJS mon_log.service.ts；这两张表无租户列、无 del_flag，硬删除
// 排序列走白名单（防 SQL 注入）；过滤项 LIKE/=，日期范围直传 oper_time/login_time 比较
#include "modules/monitor/db_monlog.h"
#include "common/db_internal.h"

#include <mysql/mysql.h>
#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// 执行 SELECT，返回结果集（调用方 mysql_free_result）。失败打印并返回 NULL。调用方持锁
static MYSQL_RES *q(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    fprintf(stderr, "[db_monlog] 查询失败: %s\nSQL: %s\n", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，返回受影响行数；失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    fprintf(stderr, "[db_monlog] 执行失败: %s\nSQL: %s\n", mysql_error(c), sql);
    return -1;
  }
  return (int)mysql_affected_rows(c);
}

// 程序 id 数组 → "(1,2,3)"；count<=0 时写 "(0)"（防空 IN 语法错，0 不会命中真实主键）
static void id_in(char *buf, int size, const long *ids, int count) {
  int off = snprintf(buf, size, "(");
  if (count <= 0) { snprintf(buf + off, size - off, "0)"); return; }
  for (int i = 0; i < count; i++) off += snprintf(buf + off, size - off, "%s%ld", i ? "," : "", ids[i]);
  snprintf(buf + off, size - off, ")");
}

// 排序方向：is_asc=="descending" → DESC，否则 ASC（对齐 NestJS）
static const char *order_dir(const char *is_asc) {
  return (is_asc && strcmp(is_asc, "descending") == 0) ? "DESC" : "ASC";
}

// 把白名单列名映射为真实库列名（驼峰前端字段→蛇形库列），未命中返回 NULL（不排序）
static const char *operlog_sort_col(const char *col) {
  if (!col || !col[0]) return NULL;
  if (strcmp(col, "operId") == 0) return "oper_id";
  if (strcmp(col, "title") == 0) return "title";
  if (strcmp(col, "businessType") == 0) return "business_type";
  if (strcmp(col, "operName") == 0) return "oper_name";
  if (strcmp(col, "operTime") == 0) return "oper_time";
  if (strcmp(col, "status") == 0) return "status";
  return NULL;
}

static const char *logininfor_sort_col(const char *col) {
  if (!col || !col[0]) return NULL;
  if (strcmp(col, "infoId") == 0) return "info_id";
  if (strcmp(col, "userName") == 0) return "user_name";
  if (strcmp(col, "ipaddr") == 0) return "ipaddr";
  if (strcmp(col, "loginTime") == 0) return "login_time";
  if (strcmp(col, "status") == 0) return "status";
  if (strcmp(col, "riskScore") == 0) return "risk_score";
  return NULL;
}

// ========== 操作日志 写入 ==========

// UTC now → "YYYY-MM-DD HH:mm:ss"
static void utc_now_str(char *out, int out_size) {
  time_t t = time(NULL);
  struct tm g;
  gmtime_r(&t, &g);
  strftime(out, out_size, "%Y-%m-%d %H:%M:%S", &g);
}

void db_oper_log_insert(const char *title, const char *business_type, const char *method,
                        const char *request_method, const char *oper_name, const char *dept_name,
                        const char *oper_url, const char *oper_ip, const char *oper_param,
                        int status, const char *error_msg) {
  char now[20];
  utc_now_str(now, sizeof(now));
  db_lock();
  // 堆缓冲转义所有用户/上下文可控串，杜绝定长栈溢出
  char *e_title = db_escape_dup(title);
  char *e_btype = db_escape_dup(business_type && business_type[0] ? business_type : "0");
  char *e_method = db_escape_dup(method);
  char *e_rmethod = db_escape_dup(request_method);
  char *e_oname = db_escape_dup(oper_name);
  char *e_dname = db_escape_dup(dept_name);
  char *e_url = db_escape_dup(oper_url);
  char *e_ip = db_escape_dup(oper_ip);
  char *e_param = db_escape_dup(oper_param);
  char *e_emsg = db_escape_dup(error_msg);
  if (e_title && e_btype && e_method && e_rmethod && e_oname && e_dname && e_url && e_ip && e_param && e_emsg) {
    // operator_type 固定 '1'(后台用户)；oper_param/errorMsg 截断由列宽兜底
    size_t cap = 4096 + strlen(e_title) + strlen(e_method) + strlen(e_url) + strlen(e_param) + strlen(e_emsg);
    char *sql = malloc(cap);
    if (sql) {
      snprintf(sql, cap,
        "INSERT INTO mon_oper_log (title, business_type, method, request_method, operator_type, "
        "oper_name, dept_name, oper_url, oper_ip, oper_param, json_result, status, errorMsg, oper_time) "
        "VALUES ('%s','%s','%s','%s','1','%s','%s','%s','%s',LEFT('%s',2000),'',%d,LEFT('%s',2000),'%s')",
        e_title, e_btype, e_method, e_rmethod, e_oname, e_dname, e_url, e_ip, e_param, status, e_emsg, now);
      if (mysql_query(db_conn(), sql) != 0)
        fprintf(stderr, "[db_monlog] oper_log 写入失败: %s\n", mysql_error(db_conn()));
      free(sql);
    }
  }
  free(e_title); free(e_btype); free(e_method); free(e_rmethod); free(e_oname);
  free(e_dname); free(e_url); free(e_ip); free(e_param); free(e_emsg);
  db_unlock();
}

// ========== 操作日志 列表 ==========

char *db_operlog_list_json(const char *title, const char *oper_name, const char *business_type,
                           const char *status, const char *begin, const char *end,
                           const char *order_by_column, const char *is_asc, int page_num, int page_size) {
  char where[2048];
  int wo = 0;

  db_lock();
  wo += snprintf(where + wo, sizeof(where) - wo, "1=1");
  if (title && title[0]) {
    char *esc = db_escape_dup(title);
    if (esc) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND title LIKE '%%%s%%'", esc); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } free(esc); }
  }
  if (oper_name && oper_name[0]) {
    char *esc = db_escape_dup(oper_name);
    if (esc) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND oper_name LIKE '%%%s%%'", esc); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } free(esc); }
  }
  if (business_type && business_type[0]) {
    char *esc = db_escape_dup(business_type);
    if (esc) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND business_type='%s'", esc); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } free(esc); }
  }
  if (status && status[0]) {
    char *esc = db_escape_dup(status);
    if (esc) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND status='%s'", esc); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } free(esc); }
  }
  if (begin && begin[0]) {
    char *esc = db_escape_dup(begin);
    if (esc) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND oper_time >= '%s'", esc); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } free(esc); }
  }
  if (end && end[0]) {
    char *esc = db_escape_dup(end);
    if (esc) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND oper_time <= '%s'", esc); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } free(esc); }
  }

  // total
  long total = 0;
  char csql[2200];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM mon_oper_log WHERE %s", where);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  // ORDER BY：可选前端排序列（白名单），再恒按 oper_time DESC（对齐 NestJS addOrderBy）
  char order[128];
  const char *sort_col = operlog_sort_col(order_by_column);
  if (sort_col) snprintf(order, sizeof(order), " ORDER BY %s %s, oper_time DESC", sort_col, order_dir(is_asc));
  else snprintf(order, sizeof(order), " ORDER BY oper_time DESC");

  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[2600];
  snprintf(sql, sizeof(sql),
    "SELECT oper_id, title, business_type, method, request_method, operator_type, oper_name, "
    "dept_name, oper_url, oper_ip, oper_location, oper_param, json_result, status, errorMsg, oper_time "
    "FROM mon_oper_log WHERE %s%s LIMIT %d, %d", where, order, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "operId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "title", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "businessType", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "method", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "requestMethod", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "operatorType", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "operName", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "deptName", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "operUrl", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "operIp", row[9] ? row[9] : "");
      cJSON_AddStringToObject(o, "operLocation", row[10] ? row[10] : "");
      cJSON_AddStringToObject(o, "operParam", row[11] ? row[11] : "");
      cJSON_AddStringToObject(o, "jsonResult", row[12] ? row[12] : "");
      cJSON_AddNumberToObject(o, "status", row[13] ? (double)atol(row[13]) : 0);
      cJSON_AddStringToObject(o, "errorMsg", row[14] ? row[14] : "");
      cJSON_AddStringToObject(o, "operTime", row[15] ? row[15] : "");
      cJSON_AddItemToArray(rows, o);
    }
    mysql_free_result(res);
  }
  db_unlock();

  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "rows", rows);
  cJSON_AddNumberToObject(data, "total", (double)total);
  char *out = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  return out;
}

db_result_t db_operlog_delete(const long *oper_ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  id_in(in, sizeof(in), oper_ids, count);
  char sql[4300];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM mon_oper_log WHERE oper_id IN %s", in);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

db_result_t db_operlog_clean(void) {
  db_result_t out = { 0 };
  db_lock();
  int aff = exec_sql("DELETE FROM mon_oper_log");
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "清空失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

// ========== 登录日志 写入 ==========

void db_logininfor_insert(const char *user_name, const char *ipaddr, const char *login_location,
                          const char *browser, const char *os, const char *msg, bool success) {
  char now[20];
  utc_now_str(now, sizeof(now));
  db_lock();
  char *e_user = db_escape_dup(user_name);
  char *e_ip = db_escape_dup(ipaddr);
  char *e_loc = db_escape_dup(login_location);
  char *e_browser = db_escape_dup(browser);
  char *e_os = db_escape_dup(os);
  char *e_msg = db_escape_dup(msg);
  if (e_user && e_ip && e_loc && e_browser && e_os && e_msg) {
    char sql[2048];
    snprintf(sql, sizeof(sql),
      "INSERT INTO mon_logininfor (user_name, ipaddr, login_location, browser, os, status, msg, "
      "login_time, risk_score, risk_detail) "
      "VALUES (LEFT('%s',50),LEFT('%s',128),LEFT('%s',255),LEFT('%s',50),LEFT('%s',50),'%s',LEFT('%s',255),'%s',0,'')",
      e_user, e_ip, e_loc, e_browser, e_os, success ? "0" : "1", e_msg, now);
    if (mysql_query(db_conn(), sql) != 0)
      fprintf(stderr, "[db_monlog] logininfor 写入失败: %s\n", mysql_error(db_conn()));
  }
  free(e_user); free(e_ip); free(e_loc); free(e_browser); free(e_os); free(e_msg);
  db_unlock();
}

// ========== 登录日志 列表 ==========

char *db_logininfor_list_json(const char *ipaddr, const char *user_name, const char *status,
                              const char *begin, const char *end,
                              const char *order_by_column, const char *is_asc, int page_num, int page_size) {
  char where[2048];
  int wo = 0;

  db_lock();
  wo += snprintf(where + wo, sizeof(where) - wo, "1=1");
  if (ipaddr && ipaddr[0]) {
    char *esc = db_escape_dup(ipaddr);
    if (esc) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND ipaddr LIKE '%%%s%%'", esc); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } free(esc); }
  }
  if (user_name && user_name[0]) {
    char *esc = db_escape_dup(user_name);
    if (esc) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND user_name LIKE '%%%s%%'", esc); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } free(esc); }
  }
  if (status && status[0]) {
    char *esc = db_escape_dup(status);
    if (esc) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND status='%s'", esc); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } free(esc); }
  }
  if (begin && begin[0]) {
    char *esc = db_escape_dup(begin);
    if (esc) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND login_time >= '%s'", esc); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } free(esc); }
  }
  if (end && end[0]) {
    char *esc = db_escape_dup(end);
    if (esc) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND login_time <= '%s'", esc); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } free(esc); }
  }

  // total
  long total = 0;
  char csql[2200];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM mon_logininfor WHERE %s", where);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  // ORDER BY：可选前端排序列（白名单），无则默认 info_id DESC
  // NestJS logininforList 无 addOrderBy 兜底，但 server_go 默认 info_id DESC（最新在前），从之
  char order[128];
  const char *sort_col = logininfor_sort_col(order_by_column);
  if (sort_col) snprintf(order, sizeof(order), " ORDER BY %s %s", sort_col, order_dir(is_asc));
  else snprintf(order, sizeof(order), " ORDER BY info_id DESC");

  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[2600];
  snprintf(sql, sizeof(sql),
    "SELECT info_id, user_name, ipaddr, login_location, browser, os, status, msg, login_time, "
    "risk_score, risk_detail FROM mon_logininfor WHERE %s%s LIMIT %d, %d", where, order, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "infoId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "userName", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "ipaddr", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "loginLocation", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "browser", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "os", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "status", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "msg", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "loginTime", row[8] ? row[8] : "");
      cJSON_AddNumberToObject(o, "riskScore", row[9] ? (double)atol(row[9]) : 0);
      cJSON_AddStringToObject(o, "riskDetail", row[10] ? row[10] : "");
      cJSON_AddItemToArray(rows, o);
    }
    mysql_free_result(res);
  }
  db_unlock();

  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "rows", rows);
  cJSON_AddNumberToObject(data, "total", (double)total);
  char *out = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  return out;
}

db_result_t db_logininfor_delete(const long *info_ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  id_in(in, sizeof(in), info_ids, count);
  char sql[4300];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM mon_logininfor WHERE info_id IN %s", in);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

db_result_t db_logininfor_clean(void) {
  db_result_t out = { 0 };
  db_lock();
  int aff = exec_sql("DELETE FROM mon_logininfor");
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "清空失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}
