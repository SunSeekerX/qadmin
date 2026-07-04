// sys_notice 公告 CRUD 查询实现（db_notice.h 声明的落地）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 列名/逻辑逐字对齐 NestJS sys_notice.service.ts；sys_notice 无 del_flag，硬删除
// 多租户：tenant_id<0 不过滤；>=0 按该租户过滤/落号；编辑沿用既有租户号
#include "modules/system/db_notice.h"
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
    log_error("db_notice", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，返回受影响行数；失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_notice", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
    return -1;
  }
  return (int)mysql_affected_rows(c);
}

// 租户过滤片段：tenant_id>=0 → " AND <alias>.tenant_id=N"，否则空串。alias 为程序常量（安全）
static void tenant_and(char *buf, int size, const char *alias, long tenant_id) {
  if (tenant_id >= 0) snprintf(buf, size, " AND %s.tenant_id=%ld", alias, tenant_id);
  else buf[0] = '\0';
}

// UTC now "YYYY-MM-DD HH:MM:SS"（进程恒 UTC，时间显式写入）
static void utc_now(char *out, int size) {
  time_t t = time(NULL);
  struct tm tmv;
  gmtime_r(&t, &tmv);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tmv);
}

// 取公告的租户号（编辑时沿用）。found 写回
static long find_tenant(long notice_id, long tenant_id, bool *found) {
  char ten[64], sql[256];
  tenant_and(ten, sizeof(ten), "sys_notice", tenant_id);
  snprintf(sql, sizeof(sql), "SELECT tenant_id FROM sys_notice WHERE notice_id=%ld%s LIMIT 1", notice_id, ten);
  long out = 0;
  *found = false;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) { out = row[0] ? atol(row[0]) : 0; *found = true; }
    mysql_free_result(res);
  }
  return out;
}

// ========== 列表分页 ==========

char *db_notice_list_json(const char *notice_title, const char *create_by, const char *notice_type,
                          long tenant_id, int page_num, int page_size) {
  char where[1024];
  int woff = 0;
  char ten[64];

  db_lock();
  tenant_and(ten, sizeof(ten), "sys_notice", tenant_id);
  woff += snprintf(where + woff, sizeof(where) - woff, "1=1%s", ten);
  if (notice_title && notice_title[0]) {
    char *esc = db_escape_dup(notice_title);
    if (esc) { int _n = snprintf(where + woff, sizeof(where) - woff, " AND notice_title LIKE '%%%s%%'", esc); if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; } free(esc); }
  }
  if (create_by && create_by[0]) {
    char *esc = db_escape_dup(create_by);
    if (esc) { int _n = snprintf(where + woff, sizeof(where) - woff, " AND create_by LIKE '%%%s%%'", esc); if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; } free(esc); }
  }
  if (notice_type && notice_type[0]) {
    char *esc = db_escape_dup(notice_type);
    if (esc) { int _n = snprintf(where + woff, sizeof(where) - woff, " AND notice_type='%s'", esc); if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; } free(esc); }
  }

  // total
  long total = 0;
  char csql[1200];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM sys_notice WHERE %s", where);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  // rows（select 字段对齐 NestJS list select，不含 noticeContent）
  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[1400];
  snprintf(sql, sizeof(sql),
    "SELECT notice_id, notice_title, create_by, create_time, notice_type, status "
    "FROM sys_notice WHERE %s LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "noticeId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "noticeTitle", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "createBy", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "createTime", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "noticeType", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "status", row[5] ? row[5] : "");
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

// ========== 单公告 findById（含 noticeContent） ==========

char *db_notice_one_json(long notice_id, long tenant_id) {
  char ten[64], sql[512];
  db_lock();
  tenant_and(ten, sizeof(ten), "sys_notice", tenant_id);
  snprintf(sql, sizeof(sql),
    "SELECT notice_id, notice_title, notice_type, notice_content, status, create_by, create_time "
    "FROM sys_notice WHERE notice_id=%ld%s LIMIT 1", notice_id, ten);
  cJSON *o = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "noticeId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "noticeTitle", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "noticeType", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "noticeContent", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "status", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "createBy", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "createTime", row[6] ? row[6] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

// ========== 新增/编辑 ==========

db_result_t db_notice_add_or_update(long notice_id, const char *notice_title, const char *notice_type,
                                    const char *notice_content, const char *status, const char *remark,
                                    const char *cu_by, long tenant_id) {
  db_result_t out = { 0 };
  db_lock();

  bool is_update = notice_id > 0;
  long eff_tenant = tenant_id;  // 编辑沿用既有租户号
  if (is_update) {
    bool found = false;
    long t = find_tenant(notice_id, tenant_id, &found);
    if (!found) {
      snprintf(out.err, sizeof(out.err), "公告不存在或不属于当前租户");
      db_unlock();
      return out;
    }
    eff_tenant = t;
  }

  char now[32];
  utc_now(now, sizeof(now));
  char *title_esc = db_escape_dup(notice_title ? notice_title : "");
  char *type_esc = db_escape_dup(notice_type ? notice_type : "");
  char *by_esc = db_escape_dup(cu_by ? cu_by : "");
  char *remark_esc = db_escape_dup(remark ? remark : "");
  char *status_esc = db_escape_dup((status && status[0]) ? status : "0");

  // noticeContent 可能很大，单独转义到堆缓冲（2*len+1）
  const char *content_in = notice_content ? notice_content : "";
  size_t clen = strlen(content_in);
  char *content_esc = malloc(clen * 2 + 1);
  if (!title_esc || !type_esc || !by_esc || !remark_esc || !status_esc || !content_esc) {
    snprintf(out.err, sizeof(out.err), "内存不足");
    free(title_esc); free(type_esc); free(by_esc); free(remark_esc); free(status_esc); free(content_esc);
    db_unlock();
    return out;
  }
  db_escape(content_esc, content_in);

  // SQL 缓冲随内容大小（content_esc + 固定头）
  size_t sqlsize = clen * 2 + 1024;
  char *sql = malloc(sqlsize);
  if (!sql) {
    free(title_esc); free(type_esc); free(by_esc); free(remark_esc); free(status_esc); free(content_esc);
    snprintf(out.err, sizeof(out.err), "内存不足");
    db_unlock();
    return out;
  }
  if (is_update) {
    snprintf(sql, sqlsize,
      "UPDATE sys_notice SET notice_title='%s', notice_type='%s', notice_content='%s', "
      "status='%s', remark='%s', update_by='%s', update_time='%s' WHERE notice_id=%ld",
      title_esc, type_esc, content_esc, status_esc, remark_esc, by_esc, now, notice_id);
    if (exec_sql(sql) < 0) {
      snprintf(out.err, sizeof(out.err), "更新失败");
      free(title_esc); free(type_esc); free(by_esc); free(remark_esc); free(status_esc);
      free(content_esc); free(sql); db_unlock();
      return out;
    }
    out.affected = notice_id;
  } else {
    snprintf(sql, sqlsize,
      "INSERT INTO sys_notice (notice_title, notice_type, notice_content, status, remark, tenant_id, "
      "create_by, update_by, create_time, update_time) "
      "VALUES ('%s', '%s', '%s', '%s', '%s', %ld, '%s', '%s', '%s', '%s')",
      title_esc, type_esc, content_esc, status_esc, remark_esc,
      eff_tenant < 0 ? 0 : eff_tenant, by_esc, by_esc, now, now);
    if (exec_sql(sql) < 0) {
      snprintf(out.err, sizeof(out.err), "新增失败");
      free(title_esc); free(type_esc); free(by_esc); free(remark_esc); free(status_esc);
      free(content_esc); free(sql); db_unlock();
      return out;
    }
    out.affected = (long)mysql_insert_id(db_conn());
  }
  free(title_esc); free(type_esc); free(by_esc); free(remark_esc); free(status_esc);
  free(content_esc);
  free(sql);

  db_unlock();
  out.ok = true;
  return out;
}

// ========== 删除（硬删，IN 一条 SQL） ==========

db_result_t db_notice_delete(const long *notice_ids, int count, long tenant_id) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  int off = snprintf(in, sizeof(in), "(");
  for (int i = 0; i < count; i++) { int _n = snprintf(in + off, sizeof(in) - off, "%s%ld", i ? "," : "", notice_ids[i]); if (_n > 0) { off += _n; if (off >= (int)sizeof(in)) off = (int)sizeof(in) - 1; } }
  snprintf(in + off, sizeof(in) - off, ")");

  char ten[64], sql[4400];
  db_lock();
  tenant_and(ten, sizeof(ten), "sys_notice", tenant_id);
  snprintf(sql, sizeof(sql), "DELETE FROM sys_notice WHERE notice_id IN %s%s", in, ten);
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
