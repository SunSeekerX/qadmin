// 导航管理 CRUD 查询实现（db_nav.h 声明的落地）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 列名/逻辑逐字对齐 NestJS nav.service.ts；biz_nav_* 为全局表，硬删除，无租户隔离
// 注意：biz_nav_website 的分类外键 DB 列名为 camelCase `categoryId`（见 init.sql），SQL 照写
#include "modules_biz/nav/db_nav.h"
#include "common/db_internal.h"
#include "common/log.h"

#include <mysql/mysql.h>
#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// 写操作命中不存在记录时置于 db_result_t.affected 的哨兵，handler 据此返 NOT_FOUND(404) 对齐 NestJS NotFoundException
#define NAV_NOT_FOUND (-404L)

// 执行 SELECT，返回结果集（调用方 mysql_free_result）。失败打印并返回 NULL。调用方持锁
static MYSQL_RES *q(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_nav", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，返回受影响行数；失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_nav", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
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

// 分类是否存在。调用方持锁
static bool category_exists_locked(long id) {
  char sql[128];
  snprintf(sql, sizeof(sql), "SELECT 1 FROM biz_nav_category WHERE id=%ld LIMIT 1", id);
  bool found = false;
  MYSQL_RES *res = q(sql);
  if (res) {
    if (mysql_fetch_row(res)) found = true;
    mysql_free_result(res);
  }
  return found;
}

// ========== 分类 ==========

char *db_nav_category_list_json(int page_num, int page_size) {
  db_lock();
  long total = 0;
  MYSQL_RES *cres = q("SELECT COUNT(*) FROM biz_nav_category");
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[256];
  snprintf(sql, sizeof(sql),
    "SELECT id, name, sort, create_time, update_time, create_by, update_by, remark "
    "FROM biz_nav_category ORDER BY sort ASC, create_time ASC LIMIT %d, %d", skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddNumberToObject(o, "sort", row[2] ? (double)atol(row[2]) : 0);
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

char *db_nav_category_one_json(long id) {
  char sql[256];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT id, name, sort, create_time, update_time, create_by, update_by, remark "
    "FROM biz_nav_category WHERE id=%ld LIMIT 1", id);
  cJSON *o = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddNumberToObject(o, "sort", row[2] ? (double)atol(row[2]) : 0);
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

db_result_t db_nav_category_create(const char *name, const long *sort, const char *remark, const char *cu_by) {
  db_result_t out = { 0 };
  char now[32]; utc_now(now, sizeof(now));
  db_lock();
  char *name_esc = db_escape_dup(name);
  char *remark_esc = db_escape_dup(remark);
  char *by_esc = db_escape_dup(cu_by);
  if (!name_esc || !remark_esc || !by_esc) {
    free(name_esc); free(remark_esc); free(by_esc);
    snprintf(out.err, sizeof(out.err), "创建失败");
    db_unlock();
    return out;
  }
  long sort_v = sort ? *sort : 0;
  size_t sql_size = strlen(name_esc) + strlen(remark_esc) + strlen(by_esc) * 2 + 256;
  char *sql = malloc(sql_size);
  if (!sql) {
    free(name_esc); free(remark_esc); free(by_esc);
    snprintf(out.err, sizeof(out.err), "创建失败");
    db_unlock();
    return out;
  }
  snprintf(sql, sql_size,
    "INSERT INTO biz_nav_category (name, sort, remark, create_by, update_by, create_time, update_time) "
    "VALUES ('%s', %ld, '%s', '%s', '%s', '%s', '%s')",
    name_esc, sort_v, remark_esc, by_esc, by_esc, now, now);
  free(name_esc); free(remark_esc); free(by_esc);
  if (exec_sql(sql) < 0) {
    free(sql);
    snprintf(out.err, sizeof(out.err), "创建失败");
    db_unlock();
    return out;
  }
  free(sql);
  out.affected = (long)mysql_insert_id(db_conn());
  db_unlock();
  out.ok = true;
  return out;
}

db_result_t db_nav_category_update(long id, const char *name, const long *sort, const char *remark, const char *by) {
  db_result_t out = { 0 };
  db_lock();
  if (!category_exists_locked(id)) {
    out.affected = NAV_NOT_FOUND;
    snprintf(out.err, sizeof(out.err), "分类ID %ld 不存在", id);
    db_unlock();
    return out;
  }
  char now[32]; utc_now(now, sizeof(now));
  char *name_esc = name ? db_escape_dup(name) : NULL;
  char *remark_esc = remark ? db_escape_dup(remark) : NULL;
  char *by_esc = db_escape_dup(by);
  if ((name && !name_esc) || (remark && !remark_esc) || !by_esc) {
    free(name_esc); free(remark_esc); free(by_esc);
    snprintf(out.err, sizeof(out.err), "更新失败");
    db_unlock();
    return out;
  }
  size_t set_size = (name_esc ? strlen(name_esc) : 0) + (remark_esc ? strlen(remark_esc) : 0) + strlen(by_esc) + 256;
  char *set = malloc(set_size);
  if (!set) {
    free(name_esc); free(remark_esc); free(by_esc);
    snprintf(out.err, sizeof(out.err), "更新失败");
    db_unlock();
    return out;
  }
  int off = 0;
  if (name_esc) off += snprintf(set + off, set_size - off, "name='%s', ", name_esc);
  if (sort) off += snprintf(set + off, set_size - off, "sort=%ld, ", *sort);
  if (remark_esc) off += snprintf(set + off, set_size - off, "remark='%s', ", remark_esc);
  off += snprintf(set + off, set_size - off, "update_by='%s', update_time='%s'", by_esc, now);
  free(name_esc); free(remark_esc); free(by_esc);

  size_t sql_size = set_size + 128;
  char *sql = malloc(sql_size);
  if (!sql) {
    free(set);
    snprintf(out.err, sizeof(out.err), "更新失败");
    db_unlock();
    return out;
  }
  snprintf(sql, sql_size, "UPDATE biz_nav_category SET %s WHERE id=%ld", set, id);
  free(set);
  if (exec_sql(sql) < 0) {
    free(sql);
    snprintf(out.err, sizeof(out.err), "更新失败");
    db_unlock();
    return out;
  }
  free(sql);
  db_unlock();
  out.ok = true;
  out.affected = id;
  return out;
}

db_result_t db_nav_category_delete(long id) {
  db_result_t out = { 0 };
  db_lock();
  if (!category_exists_locked(id)) {
    out.affected = NAV_NOT_FOUND;
    snprintf(out.err, sizeof(out.err), "分类ID %ld 不存在", id);
    db_unlock();
    return out;
  }
  char sql[256];
  // 先删该分类下所有网站，再删分类
  snprintf(sql, sizeof(sql), "DELETE FROM biz_nav_website WHERE categoryId=%ld", id);
  if (exec_sql(sql) < 0) {
    snprintf(out.err, sizeof(out.err), "删除失败");
    db_unlock();
    return out;
  }
  snprintf(sql, sizeof(sql), "DELETE FROM biz_nav_category WHERE id=%ld", id);
  if (exec_sql(sql) < 0) {
    snprintf(out.err, sizeof(out.err), "删除失败");
    db_unlock();
    return out;
  }
  db_unlock();
  out.ok = true;
  return out;
}

db_result_t db_nav_category_delete_many(const long *ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  int off = snprintf(in, sizeof(in), "(");
  for (int i = 0; i < count; i++) { int _n = snprintf(in + off, sizeof(in) - off, "%s%ld", i ? "," : "", ids[i]); if (_n > 0) { off += _n; if (off >= (int)sizeof(in)) off = (int)sizeof(in) - 1; } }
  snprintf(in + off, sizeof(in) - off, ")");

  char sql[4300];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM biz_nav_website WHERE categoryId IN %s", in);
  if (exec_sql(sql) < 0) {
    snprintf(out.err, sizeof(out.err), "删除失败");
    db_unlock();
    return out;
  }
  snprintf(sql, sizeof(sql), "DELETE FROM biz_nav_category WHERE id IN %s", in);
  if (exec_sql(sql) < 0) {
    snprintf(out.err, sizeof(out.err), "删除失败");
    db_unlock();
    return out;
  }
  db_unlock();
  out.ok = true;
  return out;
}

// ========== 网站 ==========

// 组装单个网站行到 cJSON 对象（select 全字段）。row 字段顺序须与 SELECT 一致
static cJSON *website_row_obj(MYSQL_ROW row) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
  cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
  cJSON_AddStringToObject(o, "description", row[2] ? row[2] : "");
  cJSON_AddStringToObject(o, "url", row[3] ? row[3] : "");
  if (row[4]) cJSON_AddStringToObject(o, "color", row[4]);
  else cJSON_AddNullToObject(o, "color");
  cJSON_AddNumberToObject(o, "sort", row[5] ? (double)atol(row[5]) : 0);
  cJSON_AddNumberToObject(o, "categoryId", row[6] ? (double)atol(row[6]) : 0);
  cJSON_AddStringToObject(o, "createTime", row[7] ? row[7] : "");
  cJSON_AddStringToObject(o, "updateTime", row[8] ? row[8] : "");
  cJSON_AddStringToObject(o, "createBy", row[9] ? row[9] : "");
  cJSON_AddStringToObject(o, "updateBy", row[10] ? row[10] : "");
  cJSON_AddStringToObject(o, "remark", row[11] ? row[11] : "");
  return o;
}

#define WEBSITE_SELECT \
  "SELECT id, name, description, url, color, sort, categoryId, " \
  "create_time, update_time, create_by, update_by, remark FROM biz_nav_website"

char *db_nav_website_list_all_json(void) {
  db_lock();
  cJSON *arr = cJSON_CreateArray();
  MYSQL_RES *res = q(WEBSITE_SELECT " ORDER BY sort ASC");
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) cJSON_AddItemToArray(arr, website_row_obj(row));
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

char *db_nav_website_one_json(long id) {
  char sql[512];
  db_lock();
  snprintf(sql, sizeof(sql), WEBSITE_SELECT " WHERE id=%ld LIMIT 1", id);
  cJSON *o = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) o = website_row_obj(row);
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

char *db_nav_website_by_category_json(long category_id) {
  char sql[512];
  db_lock();
  snprintf(sql, sizeof(sql), WEBSITE_SELECT " WHERE categoryId=%ld ORDER BY sort ASC", category_id);
  cJSON *arr = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) cJSON_AddItemToArray(arr, website_row_obj(row));
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

char *db_nav_website_by_category_paging_json(long category_id, int page_num, int page_size) {
  db_lock();
  long total = 0;
  char csql[256];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM biz_nav_website WHERE categoryId=%ld", category_id);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[640];
  snprintf(sql, sizeof(sql),
    WEBSITE_SELECT " WHERE categoryId=%ld ORDER BY sort ASC, create_time ASC LIMIT %d, %d",
    category_id, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) cJSON_AddItemToArray(rows, website_row_obj(row));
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

db_result_t db_nav_website_create(const char *name, const char *description, const char *url,
                                  const char *color, const long *sort, long category_id,
                                  const char *remark, const char *cu_by, bool *category_not_found) {
  db_result_t out = { 0 };
  if (category_not_found) *category_not_found = false;
  db_lock();
  if (!category_exists_locked(category_id)) {
    if (category_not_found) *category_not_found = true;
    out.affected = NAV_NOT_FOUND;
    snprintf(out.err, sizeof(out.err), "分类ID %ld 不存在", category_id);
    db_unlock();
    return out;
  }
  char now[32]; utc_now(now, sizeof(now));
  char *name_esc = db_escape_dup(name);
  char *desc_esc = db_escape_dup(description);
  char *url_esc = db_escape_dup(url);
  char *remark_esc = db_escape_dup(remark);
  char *by_esc = db_escape_dup(cu_by);
  char *color_esc = (color && color[0]) ? db_escape_dup(color) : NULL;
  if (!name_esc || !desc_esc || !url_esc || !remark_esc || !by_esc || ((color && color[0]) && !color_esc)) {
    free(name_esc); free(desc_esc); free(url_esc); free(remark_esc); free(by_esc); free(color_esc);
    snprintf(out.err, sizeof(out.err), "创建失败");
    db_unlock();
    return out;
  }
  long sort_v = sort ? *sort : 0;

  size_t color_field_size = color_esc ? strlen(color_esc) + 8 : 8;
  char *color_field = malloc(color_field_size);
  if (!color_field) {
    free(name_esc); free(desc_esc); free(url_esc); free(remark_esc); free(by_esc); free(color_esc);
    snprintf(out.err, sizeof(out.err), "创建失败");
    db_unlock();
    return out;
  }
  if (color_esc) snprintf(color_field, color_field_size, "'%s'", color_esc);
  else snprintf(color_field, color_field_size, "NULL");

  size_t sql_size = strlen(name_esc) + strlen(desc_esc) + strlen(url_esc) + color_field_size
                    + strlen(remark_esc) + strlen(by_esc) * 2 + 256;
  char *sql = malloc(sql_size);
  if (!sql) {
    free(name_esc); free(desc_esc); free(url_esc); free(remark_esc); free(by_esc); free(color_esc); free(color_field);
    snprintf(out.err, sizeof(out.err), "创建失败");
    db_unlock();
    return out;
  }
  snprintf(sql, sql_size,
    "INSERT INTO biz_nav_website (name, description, url, color, sort, categoryId, remark, "
    "create_by, update_by, create_time, update_time) "
    "VALUES ('%s', '%s', '%s', %s, %ld, %ld, '%s', '%s', '%s', '%s', '%s')",
    name_esc, desc_esc, url_esc, color_field, sort_v, category_id, remark_esc, by_esc, by_esc, now, now);
  free(name_esc); free(desc_esc); free(url_esc); free(remark_esc); free(by_esc); free(color_esc); free(color_field);
  if (exec_sql(sql) < 0) {
    free(sql);
    snprintf(out.err, sizeof(out.err), "创建失败");
    db_unlock();
    return out;
  }
  free(sql);
  out.affected = (long)mysql_insert_id(db_conn());
  db_unlock();
  out.ok = true;
  return out;
}

db_result_t db_nav_website_update(long id, const char *name, const char *description, const char *url,
                                  const char *color, const long *sort, const long *category_id,
                                  const char *remark, const char *by, bool *category_not_found) {
  db_result_t out = { 0 };
  if (category_not_found) *category_not_found = false;
  char sql[2048];
  db_lock();

  // 网站存在性
  snprintf(sql, sizeof(sql), "SELECT 1 FROM biz_nav_website WHERE id=%ld LIMIT 1", id);
  bool found = false;
  MYSQL_RES *eres = q(sql);
  if (eres) { if (mysql_fetch_row(eres)) found = true; mysql_free_result(eres); }
  if (!found) {
    out.affected = NAV_NOT_FOUND;
    snprintf(out.err, sizeof(out.err), "网站ID %ld 不存在", id);
    db_unlock();
    return out;
  }
  // 提供新分类时校验分类存在
  if (category_id && !category_exists_locked(*category_id)) {
    if (category_not_found) *category_not_found = true;
    out.affected = NAV_NOT_FOUND;
    snprintf(out.err, sizeof(out.err), "分类ID %ld 不存在", *category_id);
    db_unlock();
    return out;
  }

  char now[32]; utc_now(now, sizeof(now));
  char *name_esc = name ? db_escape_dup(name) : NULL;
  char *desc_esc = description ? db_escape_dup(description) : NULL;
  char *url_esc = url ? db_escape_dup(url) : NULL;
  char *color_esc = (color && color[0]) ? db_escape_dup(color) : NULL;
  char *remark_esc = remark ? db_escape_dup(remark) : NULL;
  char *by_esc = db_escape_dup(by);
  if ((name && !name_esc) || (description && !desc_esc) || (url && !url_esc)
      || ((color && color[0]) && !color_esc) || (remark && !remark_esc) || !by_esc) {
    free(name_esc); free(desc_esc); free(url_esc); free(color_esc); free(remark_esc); free(by_esc);
    snprintf(out.err, sizeof(out.err), "更新失败");
    db_unlock();
    return out;
  }
  size_t set_size = (name_esc ? strlen(name_esc) : 0) + (desc_esc ? strlen(desc_esc) : 0)
                    + (url_esc ? strlen(url_esc) : 0) + (color_esc ? strlen(color_esc) : 0)
                    + (remark_esc ? strlen(remark_esc) : 0) + strlen(by_esc) + 256;
  char *set = malloc(set_size);
  if (!set) {
    free(name_esc); free(desc_esc); free(url_esc); free(color_esc); free(remark_esc); free(by_esc);
    snprintf(out.err, sizeof(out.err), "更新失败");
    db_unlock();
    return out;
  }
  int off = 0;
  if (name_esc) off += snprintf(set + off, set_size - off, "name='%s', ", name_esc);
  if (desc_esc) off += snprintf(set + off, set_size - off, "description='%s', ", desc_esc);
  if (url_esc) off += snprintf(set + off, set_size - off, "url='%s', ", url_esc);
  if (color) {
    if (color_esc) off += snprintf(set + off, set_size - off, "color='%s', ", color_esc);
    else off += snprintf(set + off, set_size - off, "color=NULL, ");
  }
  if (sort) off += snprintf(set + off, set_size - off, "sort=%ld, ", *sort);
  if (category_id) off += snprintf(set + off, set_size - off, "categoryId=%ld, ", *category_id);
  if (remark_esc) off += snprintf(set + off, set_size - off, "remark='%s', ", remark_esc);
  off += snprintf(set + off, set_size - off, "update_by='%s', update_time='%s'", by_esc, now);
  free(name_esc); free(desc_esc); free(url_esc); free(color_esc); free(remark_esc); free(by_esc);

  size_t usql_size = set_size + 128;
  char *usql = malloc(usql_size);
  if (!usql) {
    free(set);
    snprintf(out.err, sizeof(out.err), "更新失败");
    db_unlock();
    return out;
  }
  snprintf(usql, usql_size, "UPDATE biz_nav_website SET %s WHERE id=%ld", set, id);
  free(set);
  if (exec_sql(usql) < 0) {
    free(usql);
    snprintf(out.err, sizeof(out.err), "更新失败");
    db_unlock();
    return out;
  }
  free(usql);
  db_unlock();
  out.ok = true;
  out.affected = id;
  return out;
}

db_result_t db_nav_website_delete(long id) {
  db_result_t out = { 0 };
  char sql[256];
  db_lock();
  snprintf(sql, sizeof(sql), "SELECT 1 FROM biz_nav_website WHERE id=%ld LIMIT 1", id);
  bool found = false;
  MYSQL_RES *res = q(sql);
  if (res) { if (mysql_fetch_row(res)) found = true; mysql_free_result(res); }
  if (!found) {
    out.affected = NAV_NOT_FOUND;
    snprintf(out.err, sizeof(out.err), "网站ID %ld 不存在", id);
    db_unlock();
    return out;
  }
  snprintf(sql, sizeof(sql), "DELETE FROM biz_nav_website WHERE id=%ld", id);
  if (exec_sql(sql) < 0) {
    snprintf(out.err, sizeof(out.err), "删除失败");
    db_unlock();
    return out;
  }
  db_unlock();
  out.ok = true;
  return out;
}

db_result_t db_nav_website_delete_many(const long *ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  int off = snprintf(in, sizeof(in), "(");
  for (int i = 0; i < count; i++) { int _n = snprintf(in + off, sizeof(in) - off, "%s%ld", i ? "," : "", ids[i]); if (_n > 0) { off += _n; if (off >= (int)sizeof(in)) off = (int)sizeof(in) - 1; } }
  snprintf(in + off, sizeof(in) - off, ")");

  char sql[4300];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM biz_nav_website WHERE id IN %s", in);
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

// ========== 通用 ==========

db_result_t db_nav_update_sort(int is_website, long id, long sort) {
  db_result_t out = { 0 };
  char now[32]; utc_now(now, sizeof(now));
  const char *table = is_website ? "biz_nav_website" : "biz_nav_category";
  char sql[256];
  db_lock();
  snprintf(sql, sizeof(sql), "UPDATE %s SET sort=%ld, update_time='%s' WHERE id=%ld", table, sort, now, id);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) {
    snprintf(out.err, sizeof(out.err), "更新失败");
    return out;
  }
  out.ok = true;
  out.affected = aff;
  return out;
}

char *db_nav_full_data_json(void) {
  db_lock();
  // 分类（sort 升序）
  cJSON *categories = cJSON_CreateArray();
  MYSQL_RES *cres = q("SELECT id, name, sort FROM biz_nav_category ORDER BY sort ASC");
  if (cres) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(cres)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddNumberToObject(o, "sort", row[2] ? (double)atol(row[2]) : 0);
      cJSON_AddItemToObject(o, "items", cJSON_CreateArray());
      cJSON_AddItemToArray(categories, o);
    }
    mysql_free_result(cres);
  }

  // 网站（sort 升序），按 categoryId 归入对应分类 items
  MYSQL_RES *wres = q("SELECT id, name, description, url, color, sort, categoryId "
                      "FROM biz_nav_website ORDER BY sort ASC");
  if (wres) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(wres)) != NULL) {
      long cat_id = row[6] ? atol(row[6]) : 0;
      // 找到所属分类对象
      cJSON *cat = NULL;
      cJSON *it = NULL;
      cJSON_ArrayForEach(it, categories) {
        cJSON *cid = cJSON_GetObjectItem(it, "id");
        if (cid && (long)cid->valuedouble == cat_id) { cat = it; break; }
      }
      if (!cat) continue;  // 孤儿网站不展示（对齐 NestJS filter）
      cJSON *items = cJSON_GetObjectItem(cat, "items");
      cJSON *w = cJSON_CreateObject();
      cJSON_AddNumberToObject(w, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(w, "name", row[1] ? row[1] : "");
      cJSON_AddStringToObject(w, "description", row[2] ? row[2] : "");
      cJSON_AddStringToObject(w, "url", row[3] ? row[3] : "");
      if (row[4]) cJSON_AddStringToObject(w, "color", row[4]);
      else cJSON_AddNullToObject(w, "color");
      cJSON_AddNumberToObject(w, "sort", row[5] ? (double)atol(row[5]) : 0);
      cJSON_AddItemToArray(items, w);
    }
    mysql_free_result(wres);
  }
  db_unlock();

  char *out = cJSON_PrintUnformatted(categories);
  cJSON_Delete(categories);
  return out;
}
