// 随言 biz_isay CRUD 查询实现（db_isay.h 声明的落地）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 列名/逻辑逐字对齐 NestJS isay.service.ts；biz_isay 为全局表，硬删除，无租户隔离
// content 为 text 可能很大，转义到堆缓冲（2*len+1），SQL 缓冲随内容大小
#include "modules_biz/isay/db_isay.h"
#include "common/db_internal.h"
#include "common/log.h"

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
    log_error("db_isay", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，返回受影响行数；失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_isay", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
    return -1;
  }
  return (int)mysql_affected_rows(c);
}

// UTC now "YYYY-MM-DD HH:MM:SS"（进程恒 UTC，时间显式写入）
static void utc_now(char *out, int size) {
  time_t t = time(NULL);
  struct tm tmv;
  gmtime_r(&t, &tmv);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tmv);
}

// 拼 keyword 的 content LIKE 片段到 where（已持锁）
static void append_keyword(char *where, int size, int *off, const char *keyword) {
  if (keyword && keyword[0]) {
    char *esc = db_escape_dup(keyword);
    if (esc) {
      int _n = snprintf(where + *off, size - *off, " AND content LIKE '%%%s%%'", esc);
      if (_n > 0) { *off += _n; if (*off >= size) *off = size - 1; }
      free(esc);
    }
  }
}

char *db_isay_list_json(const char *status, const char *keyword, int page_num, int page_size) {
  char where[1024];
  int off = 0;
  db_lock();
  off += snprintf(where + off, sizeof(where) - off, "1=1");
  if (status && status[0]) {
    char *esc = db_escape_dup(status);
    if (esc) {
      int _n = snprintf(where + off, sizeof(where) - off, " AND status='%s'", esc);
      if (_n > 0) { off += _n; if (off >= (int)sizeof(where)) off = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  append_keyword(where, sizeof(where), &off, keyword);

  long total = 0;
  char csql[1200];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM biz_isay WHERE %s", where);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[1400];
  snprintf(sql, sizeof(sql),
    "SELECT id, content, status, create_time, update_time, create_by, update_by, remark "
    "FROM biz_isay WHERE %s ORDER BY create_time DESC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "content", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "status", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "createTime", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "updateTime", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "createBy", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "updateBy", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "remark", row[7] ? row[7] : "");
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

char *db_isay_public_list_json(const char *keyword, int page_num, int page_size) {
  char where[1024];
  int off = 0;
  db_lock();
  off += snprintf(where + off, sizeof(where) - off, "status='0'");
  append_keyword(where, sizeof(where), &off, keyword);

  long total = 0;
  char csql[1200];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM biz_isay WHERE %s", where);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[1400];
  // 公开端只 select id/content/create_time（对齐 NestJS publicList select）
  snprintf(sql, sizeof(sql),
    "SELECT id, content, create_time FROM biz_isay WHERE %s ORDER BY create_time DESC LIMIT %d, %d",
    where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "content", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "createTime", row[2] ? row[2] : "");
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

char *db_isay_one_json(long id) {
  char sql[256];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT id, content, status, create_time, update_time, create_by, update_by, remark "
    "FROM biz_isay WHERE id=%ld LIMIT 1", id);
  cJSON *o = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "content", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "status", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "createTime", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "updateTime", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "createBy", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "updateBy", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "remark", row[7] ? row[7] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

db_result_t db_isay_add(const char *content, const char *status, const char *cu_by) {
  db_result_t out = { 0 };
  char now[32]; utc_now(now, sizeof(now));
  db_lock();
  char *status_esc = db_escape_dup((status && status[0]) ? status : "0");
  char *by_esc = db_escape_dup(cu_by ? cu_by : "");
  if (!status_esc || !by_esc) {
    snprintf(out.err, sizeof(out.err), "内存不足");
    free(status_esc); free(by_esc); db_unlock();
    return out;
  }

  const char *content_in = content ? content : "";
  size_t clen = strlen(content_in);
  char *content_esc = malloc(clen * 2 + 1);
  if (!content_esc) { snprintf(out.err, sizeof(out.err), "内存不足"); free(status_esc); free(by_esc); db_unlock(); return out; }
  db_escape(content_esc, content_in);

  size_t sqlsize = clen * 2 + 512;
  char *sql = malloc(sqlsize);
  if (!sql) { free(content_esc); free(status_esc); free(by_esc); snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out; }
  snprintf(sql, sqlsize,
    "INSERT INTO biz_isay (content, status, create_by, update_by, create_time, update_time) "
    "VALUES ('%s', '%s', '%s', '%s', '%s', '%s')",
    content_esc, status_esc, by_esc, by_esc, now, now);
  if (exec_sql(sql) < 0) {
    snprintf(out.err, sizeof(out.err), "新增失败");
    free(content_esc); free(sql); free(status_esc); free(by_esc); db_unlock();
    return out;
  }
  out.affected = (long)mysql_insert_id(db_conn());
  free(content_esc); free(sql); free(status_esc); free(by_esc);
  db_unlock();
  out.ok = true;
  return out;
}

db_result_t db_isay_update(long id, const char *content, const char *status, const char *by) {
  db_result_t out = { 0 };
  char now[32]; utc_now(now, sizeof(now));
  db_lock();
  char *status_esc = db_escape_dup((status && status[0]) ? status : "0");
  char *by_esc = db_escape_dup(by ? by : "");
  if (!status_esc || !by_esc) {
    snprintf(out.err, sizeof(out.err), "内存不足");
    free(status_esc); free(by_esc); db_unlock();
    return out;
  }

  const char *content_in = content ? content : "";
  size_t clen = strlen(content_in);
  char *content_esc = malloc(clen * 2 + 1);
  if (!content_esc) { snprintf(out.err, sizeof(out.err), "内存不足"); free(status_esc); free(by_esc); db_unlock(); return out; }
  db_escape(content_esc, content_in);

  size_t sqlsize = clen * 2 + 512;
  char *sql = malloc(sqlsize);
  if (!sql) { free(content_esc); free(status_esc); free(by_esc); snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out; }
  snprintf(sql, sqlsize,
    "UPDATE biz_isay SET content='%s', status='%s', update_by='%s', update_time='%s' WHERE id=%ld",
    content_esc, status_esc, by_esc, now, id);
  if (exec_sql(sql) < 0) {
    snprintf(out.err, sizeof(out.err), "更新失败");
    free(content_esc); free(sql); free(status_esc); free(by_esc); db_unlock();
    return out;
  }
  free(content_esc); free(sql); free(status_esc); free(by_esc);
  db_unlock();
  out.ok = true;
  out.affected = id;
  return out;
}

db_result_t db_isay_delete(const long *ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  int off = snprintf(in, sizeof(in), "(");
  for (int i = 0; i < count; i++) {
    int _n = snprintf(in + off, sizeof(in) - off, "%s%ld", i ? "," : "", ids[i]);
    if (_n > 0) { off += _n; if (off >= (int)sizeof(in)) off = (int)sizeof(in) - 1; }
  }
  snprintf(in + off, sizeof(in) - off, ")");

  char sql[4300];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM biz_isay WHERE id IN %s", in);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) {
    snprintf(out.err, sizeof(out.err), "删除失败");
    return out;
  }
  out.ok = true;
  out.affected = aff;
  return out;
}
