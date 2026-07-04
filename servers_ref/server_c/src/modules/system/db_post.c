// sys_post 岗位 CRUD 查询实现（db_post.h 声明的落地）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 列名/逻辑逐字对齐 NestJS sys_post.service.ts；sys_post 无 del_flag，硬删除
// 多租户：tenant_id<0 不过滤；>=0 按该租户过滤/落号；编辑沿用既有租户号
#include "modules/system/db_post.h"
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
    log_error("db_post", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，返回受影响行数；失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_post", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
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

// 取岗位的租户号（编辑时沿用）。found 写回
static long find_tenant(long post_id, long tenant_id, bool *found) {
  char ten[64], sql[256];
  tenant_and(ten, sizeof(ten), "sys_post", tenant_id);
  snprintf(sql, sizeof(sql), "SELECT tenant_id FROM sys_post WHERE post_id=%ld%s LIMIT 1", post_id, ten);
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

char *db_post_list_json(const char *post_code, const char *post_name, const char *status,
                        long tenant_id, int page_num, int page_size) {
  char where[1024];
  int woff = 0;
  char ten[64];

  db_lock();
  tenant_and(ten, sizeof(ten), "sys_post", tenant_id);
  { int _n = snprintf(where + woff, sizeof(where) - woff, "1=1%s", ten); if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; } }
  if (post_code && post_code[0]) {
    char *esc = db_escape_dup(post_code);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND post_code LIKE '%%%s%%'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (post_name && post_name[0]) {
    char *esc = db_escape_dup(post_name);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND post_name LIKE '%%%s%%'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (status && status[0]) {
    char *esc = db_escape_dup(status);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND status='%s'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }

  // total
  long total = 0;
  char csql[1200];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM sys_post WHERE %s", where);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  // rows（select 字段对齐 NestJS list select）
  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[1400];
  snprintf(sql, sizeof(sql),
    "SELECT post_id, post_code, post_name, create_time, post_sort, status, create_by, remark "
    "FROM sys_post WHERE %s ORDER BY post_sort ASC, create_time ASC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "postId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "postCode", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "postName", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "createTime", row[3] ? row[3] : "");
      cJSON_AddNumberToObject(o, "postSort", row[4] ? (double)atol(row[4]) : 0);
      cJSON_AddStringToObject(o, "status", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "createBy", row[6] ? row[6] : "");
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

// ========== 单岗位 findById ==========

char *db_post_one_json(long post_id, long tenant_id) {
  char ten[64], sql[512];
  db_lock();
  tenant_and(ten, sizeof(ten), "sys_post", tenant_id);
  snprintf(sql, sizeof(sql),
    "SELECT post_id, post_code, post_name, post_sort, status, create_time, create_by, remark, "
    "update_time, update_by, tenant_id "
    "FROM sys_post WHERE post_id=%ld%s LIMIT 1", post_id, ten);
  cJSON *o = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "postId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "postCode", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "postName", row[2] ? row[2] : "");
      cJSON_AddNumberToObject(o, "postSort", row[3] ? (double)atol(row[3]) : 0);
      cJSON_AddStringToObject(o, "status", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "createTime", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "createBy", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "remark", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "updateTime", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "updateBy", row[9] ? row[9] : "");
      cJSON_AddNumberToObject(o, "tenantId", row[10] ? (double)atol(row[10]) : 0);
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

// ========== 岗位编码查重 ==========

bool db_post_code_exists(const char *post_code, long tenant_id) {
  char ten[64], sql[512];
  bool exists = false;
  db_lock();
  tenant_and(ten, sizeof(ten), "sys_post", tenant_id);
  char *esc = db_escape_dup(post_code ? post_code : "");
  if (!esc) { db_unlock(); return false; }
  snprintf(sql, sizeof(sql), "SELECT 1 FROM sys_post WHERE post_code='%s'%s LIMIT 1", esc, ten);
  free(esc);
  MYSQL_RES *res = q(sql);
  if (res) {
    if (mysql_fetch_row(res)) exists = true;
    mysql_free_result(res);
  }
  db_unlock();
  return exists;
}

// ========== 新增/编辑 ==========

db_result_t db_post_add_or_update(long post_id, const char *post_code, const char *post_name,
                                  long post_sort, const char *status, const char *remark,
                                  const char *cu_by, long tenant_id) {
  db_result_t out = { 0 };
  db_lock();

  bool is_update = post_id > 0;
  long eff_tenant = tenant_id;  // 编辑沿用既有租户号
  if (is_update) {
    bool found = false;
    long t = find_tenant(post_id, tenant_id, &found);
    if (!found) {
      snprintf(out.err, sizeof(out.err), "岗位不存在或不属于当前租户");
      db_unlock();
      return out;
    }
    eff_tenant = t;
  }

  char now[32];
  utc_now(now, sizeof(now));
  char *code_esc = db_escape_dup(post_code ? post_code : "");
  char *name_esc = db_escape_dup(post_name ? post_name : "");
  char *by_esc = db_escape_dup(cu_by ? cu_by : "");
  char *remark_esc = db_escape_dup(remark ? remark : "");
  char *status_esc = db_escape_dup((status && status[0]) ? status : "0");
  if (!code_esc || !name_esc || !by_esc || !remark_esc || !status_esc) {
    snprintf(out.err, sizeof(out.err), "内存不足");
    free(code_esc); free(name_esc); free(by_esc); free(remark_esc); free(status_esc);
    db_unlock();
    return out;
  }

  char sql[1536];
  if (is_update) {
    snprintf(sql, sizeof(sql),
      "UPDATE sys_post SET post_code='%s', post_name='%s', post_sort=%ld, status='%s', "
      "remark='%s', update_by='%s', update_time='%s' WHERE post_id=%ld",
      code_esc, name_esc, post_sort, status_esc, remark_esc, by_esc, now, post_id);
    if (exec_sql(sql) < 0) {
      snprintf(out.err, sizeof(out.err), "更新失败");
      free(code_esc); free(name_esc); free(by_esc); free(remark_esc); free(status_esc);
      db_unlock();
      return out;
    }
    out.affected = post_id;
  } else {
    snprintf(sql, sizeof(sql),
      "INSERT INTO sys_post (post_code, post_name, post_sort, status, remark, tenant_id, "
      "create_by, update_by, create_time, update_time) "
      "VALUES ('%s', '%s', %ld, '%s', '%s', %ld, '%s', '%s', '%s', '%s')",
      code_esc, name_esc, post_sort, status_esc, remark_esc,
      eff_tenant < 0 ? 0 : eff_tenant, by_esc, by_esc, now, now);
    if (exec_sql(sql) < 0) {
      snprintf(out.err, sizeof(out.err), "新增失败");
      free(code_esc); free(name_esc); free(by_esc); free(remark_esc); free(status_esc);
      db_unlock();
      return out;
    }
    out.affected = (long)mysql_insert_id(db_conn());
  }

  free(code_esc); free(name_esc); free(by_esc); free(remark_esc); free(status_esc);
  db_unlock();
  out.ok = true;
  return out;
}

// ========== 删除（硬删，IN 一条 SQL） ==========

db_result_t db_post_delete(const long *post_ids, int count, long tenant_id) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  int off = snprintf(in, sizeof(in), "(");
  for (int i = 0; i < count; i++) {
    int _n = snprintf(in + off, sizeof(in) - off, "%s%ld", i ? "," : "", post_ids[i]);
    if (_n > 0) { off += _n; if (off >= (int)sizeof(in)) off = (int)sizeof(in) - 1; }
  }
  snprintf(in + off, sizeof(in) - off, ")");

  char ten[64], sql[4400];
  db_lock();
  tenant_and(ten, sizeof(ten), "sys_post", tenant_id);
  snprintf(sql, sizeof(sql), "DELETE FROM sys_post WHERE post_id IN %s%s", in, ten);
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
