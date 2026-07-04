// sys_tenant / sys_tenant_package CRUD 查询（与 db.c 共用同一 MySQL 连接 + 锁，见 db_internal.h）
// 列名/逻辑逐字对齐 NestJS sys_tenant.service.ts + sys_tenant_package.service.ts
// 软删 del_flag '0'存在/'2'删除；package menu_ids JSON 数组列；关联表 delete+insert
// 用户输入一律 db_escape 转义；程序数据(id 数组)直接拼；租户/套餐平台级，查询不按租户过滤
#include "modules/system/db_tenant.h"
#include "common/db_internal.h"
#include "common/log.h"

#include <mysql/mysql.h>
#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// 系统租户编号（平台超管所在，受保护，禁改禁删；对齐 SysTenant.PACKAGE_ID_SYSTEM）
#define TENANT_SYSTEM_PACKAGE_ID 0

// 执行查询返回结果集（调用方 mysql_free_result）。失败打印并返回 NULL。调用方持锁
static MYSQL_RES *tn_query(const char *sql) {
  MYSQL *conn = db_conn();
  if (mysql_query(conn, sql) != 0) {
    log_error("db_tenant", "查询失败: %s\nSQL: %s", mysql_error(conn), sql);
    return NULL;
  }
  return mysql_store_result(conn);
}

// 执行写 SQL，成功返回 true（affected 写入受影响行数 / 新增主键）。调用方持锁
static bool tn_exec(const char *sql, long *out_affected, bool want_insert_id) {
  MYSQL *conn = db_conn();
  if (mysql_query(conn, sql) != 0) {
    log_error("db_tenant", "写入失败: %s\nSQL: %s", mysql_error(conn), sql);
    return false;
  }
  if (out_affected) *out_affected = want_insert_id ? (long)mysql_insert_id(conn) : (long)mysql_affected_rows(conn);
  return true;
}

// UTC now "YYYY-MM-DD HH:MM:SS"（进程恒 UTC）
static void utc_now(char *out, int size) {
  time_t t = time(NULL);
  struct tm tm_utc;
  gmtime_r(&t, &tm_utc);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tm_utc);
}

// 拼 IN (id,id,...)（程序数据，安全）
static void build_in_clause(char *buf, int size, const long *ids, int count) {
  int off = 0;
  off += snprintf(buf + off, size - off, "(");
  for (int i = 0; i < count; i++) off += snprintf(buf + off, size - off, "%s%ld", i ? "," : "", ids[i]);
  snprintf(buf + off, size - off, ")");
}

// 解析 menu_ids JSON 数组列到 out（最多 max），返回数量
static int parse_menu_ids_json(const char *json, long *out, int max) {
  int n = 0;
  if (!json || !json[0]) return 0;
  cJSON *arr = cJSON_Parse(json);
  if (cJSON_IsArray(arr)) {
    cJSON *item = NULL;
    cJSON_ArrayForEach(item, arr) {
      if (n >= max) break;
      if (cJSON_IsNumber(item)) out[n++] = (long)item->valuedouble;
    }
  }
  cJSON_Delete(arr);
  return n;
}

// 把 menu_ids 数组拼成 JSON 文本（用于 SQL 字面值，程序数据安全）。写入 buf
static void build_menu_ids_json(char *buf, int size, const long *menu_ids, int count) {
  int off = 0;
  off += snprintf(buf + off, size - off, "[");
  for (int i = 0; i < count; i++) off += snprintf(buf + off, size - off, "%s%ld", i ? "," : "", menu_ids[i]);
  snprintf(buf + off, size - off, "]");
}

// ========================================================================
// 套餐 sys_tenant_package
// ========================================================================

char *db_package_list_json(const char *name, const char *status, int page_num, int page_size) {
  char where[1024];
  int woff = 0;
  db_lock();
  woff += snprintf(where + woff, sizeof(where) - woff, "del_flag='0'");
  if (name && name[0]) {
    char *esc = db_escape_dup(name);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND name LIKE '%%%s%%'", esc);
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

  long total = 0;
  char csql[1200];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM sys_tenant_package WHERE %s", where);
  MYSQL_RES *cres = tn_query(csql);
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
    "SELECT package_id, name, status, menu_ids, create_time, create_by, remark "
    "FROM sys_tenant_package WHERE %s ORDER BY create_time ASC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = tn_query(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "packageId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "status", row[2] ? row[2] : "");
      long mids[1024];
      int mc = parse_menu_ids_json(row[3], mids, 1024);
      cJSON *arr = cJSON_CreateArray();
      for (int i = 0; i < mc; i++) cJSON_AddItemToArray(arr, cJSON_CreateNumber((double)mids[i]));
      cJSON_AddItemToObject(o, "menuIds", arr);
      cJSON_AddStringToObject(o, "createTime", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "createBy", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "remark", row[6] ? row[6] : "");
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

char *db_package_one_json(long package_id) {
  char sql[256];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT package_id, name, status, menu_ids, create_time, create_by, remark "
    "FROM sys_tenant_package WHERE package_id=%ld AND del_flag='0' LIMIT 1", package_id);
  cJSON *o = NULL;
  MYSQL_RES *res = tn_query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "packageId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "status", row[2] ? row[2] : "");
      long mids[1024];
      int mc = parse_menu_ids_json(row[3], mids, 1024);
      cJSON *arr = cJSON_CreateArray();
      for (int i = 0; i < mc; i++) cJSON_AddItemToArray(arr, cJSON_CreateNumber((double)mids[i]));
      cJSON_AddItemToObject(o, "menuIds", arr);
      cJSON_AddStringToObject(o, "createTime", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "createBy", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "remark", row[6] ? row[6] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

char *db_package_enabled_list_json(void) {
  db_lock();
  cJSON *arr = cJSON_CreateArray();
  MYSQL_RES *res = tn_query(
    "SELECT package_id, name FROM sys_tenant_package WHERE del_flag='0' AND status='0' ORDER BY create_time ASC");
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "packageId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddItemToArray(arr, o);
    }
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

// 套餐名是否已存在（内部不持锁版本，调用方持锁）
static bool package_name_exists_locked(const char *name, long exclude_id) {
  char *esc = db_escape_dup(name ? name : "");
  if (!esc) return false;
  char sql[512];
  snprintf(sql, sizeof(sql),
    "SELECT package_id FROM sys_tenant_package WHERE name='%s' AND del_flag='0'", esc);
  free(esc);
  bool dup = false;
  MYSQL_RES *res = tn_query(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      if (row[0] && atol(row[0]) != exclude_id) { dup = true; break; }
    }
    mysql_free_result(res);
  }
  return dup;
}

bool db_package_name_exists(const char *name, long exclude_id) {
  db_lock();
  bool dup = package_name_exists_locked(name, exclude_id);
  db_unlock();
  return dup;
}

db_result_t db_package_add(const char *name, const char *status, const long *menu_ids, int menu_count, const char *create_by) {
  db_result_t res = { 0 };
  char now[32]; utc_now(now, sizeof(now));
  db_lock();
  if (package_name_exists_locked(name, 0)) { db_unlock(); snprintf(res.err, sizeof(res.err), "套餐名已存在，请更换"); return res; }
  const char *e_status = (status && strcmp(status, "1") == 0) ? "1" : "0";
  char *e_name = db_escape_dup(name ? name : "");
  char *e_by = db_escape_dup(create_by ? create_by : "");
  if (!e_name || !e_by) { free(e_name); free(e_by); db_unlock(); snprintf(res.err, sizeof(res.err), "新增套餐失败"); return res; }
  int cap = 128 + menu_count * 12;
  char *menus = malloc(cap);
  build_menu_ids_json(menus, cap, menu_ids, menu_count);
  int scap = 512 + cap;
  char *sql = malloc(scap);
  snprintf(sql, scap,
    "INSERT INTO sys_tenant_package (name, status, menu_ids, del_flag, create_by, update_by, create_time, update_time, remark) "
    "VALUES ('%s','%s','%s','0','%s','%s','%s','%s','')",
    e_name, e_status, menus, e_by, e_by, now, now);
  long new_id = 0;
  bool ok = tn_exec(sql, &new_id, true);
  free(sql); free(menus); free(e_name); free(e_by);
  db_unlock();
  res.ok = ok;
  res.affected = new_id;
  if (!ok) snprintf(res.err, sizeof(res.err), "新增套餐失败");
  return res;
}

db_result_t db_package_update(long package_id, const char *name, const char *status,
                              const long *menu_ids, int menu_count, const char *update_by, int *menu_changed) {
  db_result_t res = { 0 };
  if (menu_changed) *menu_changed = 0;
  char now[32]; utc_now(now, sizeof(now));
  db_lock();
  // 读旧记录（存在性 + 旧 menu_ids 比对）
  char qsql[256];
  snprintf(qsql, sizeof(qsql), "SELECT menu_ids FROM sys_tenant_package WHERE package_id=%ld AND del_flag='0' LIMIT 1", package_id);
  long old_mids[1024];
  int old_mc = -1;
  MYSQL_RES *qres = tn_query(qsql);
  if (qres) {
    MYSQL_ROW row = mysql_fetch_row(qres);
    if (row) old_mc = parse_menu_ids_json(row[0], old_mids, 1024);
    mysql_free_result(qres);
  }
  if (old_mc < 0) { db_unlock(); snprintf(res.err, sizeof(res.err), "套餐不存在"); return res; }
  if (package_name_exists_locked(name, package_id)) { db_unlock(); snprintf(res.err, sizeof(res.err), "套餐名已存在，请更换"); return res; }

  // menu_ids 变更判定（排序无关，对齐 NestJS JSON.stringify(sort) 比对）
  int changed = (old_mc != menu_count);
  if (!changed) {
    // 集合相等判定：双向包含（数量已相等）
    for (int i = 0; i < menu_count && !changed; i++) {
      int found = 0;
      for (int j = 0; j < old_mc; j++) if (old_mids[j] == menu_ids[i]) { found = 1; break; }
      if (!found) changed = 1;
    }
  }

  const char *e_status = (status && strcmp(status, "1") == 0) ? "1" : "0";
  char *e_name = db_escape_dup(name ? name : "");
  char *e_by = db_escape_dup(update_by ? update_by : "");
  if (!e_name || !e_by) { free(e_name); free(e_by); db_unlock(); snprintf(res.err, sizeof(res.err), "编辑套餐失败"); return res; }
  int cap = 128 + menu_count * 12;
  char *menus = malloc(cap);
  build_menu_ids_json(menus, cap, menu_ids, menu_count);
  int scap = 512 + cap;
  char *sql = malloc(scap);
  snprintf(sql, scap,
    "UPDATE sys_tenant_package SET name='%s', status='%s', menu_ids='%s', update_by='%s', update_time='%s' "
    "WHERE package_id=%ld", e_name, e_status, menus, e_by, now, package_id);
  bool ok = tn_exec(sql, NULL, false);
  free(sql); free(menus); free(e_name); free(e_by);
  db_unlock();
  res.ok = ok;
  if (!ok) { snprintf(res.err, sizeof(res.err), "编辑套餐失败"); return res; }
  if (menu_changed) *menu_changed = changed;
  return res;
}

db_result_t db_package_delete(const long *package_ids, int count, const char *update_by) {
  db_result_t res = { 0 };
  if (count <= 0) { res.ok = true; return res; }
  char now[32]; utc_now(now, sizeof(now));
  char in_clause[2048];
  db_lock();
  char *e_by = db_escape_dup(update_by ? update_by : "");
  if (!e_by) { db_unlock(); snprintf(res.err, sizeof(res.err), "删除套餐失败"); return res; }
  build_in_clause(in_clause, sizeof(in_clause), package_ids, count);
  char sql[2400];
  snprintf(sql, sizeof(sql),
    "UPDATE sys_tenant_package SET del_flag='2', update_by='%s', update_time='%s' WHERE package_id IN %s",
    e_by, now, in_clause);
  long affected = 0;
  bool ok = tn_exec(sql, &affected, false);
  free(e_by);
  db_unlock();
  res.ok = ok;
  res.affected = affected;
  if (!ok) snprintf(res.err, sizeof(res.err), "删除套餐失败");
  return res;
}

bool db_package_valid(long package_id, long *out, int max, int *out_count, char *reason, char *name, int name_size) {
  if (out_count) *out_count = 0;
  if (reason) reason[0] = '\0';
  if (name) name[0] = '\0';
  char sql[256];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT name, status, menu_ids FROM sys_tenant_package WHERE package_id=%ld AND del_flag='0' LIMIT 1", package_id);
  bool ok = false;
  MYSQL_RES *res = tn_query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (!row) {
      if (reason) snprintf(reason, 16, "NOT_EXIST");
    } else {
      if (name && row[0]) snprintf(name, name_size, "%s", row[0]);
      if (row[1] && strcmp(row[1], "1") == 0) {
        if (reason) snprintf(reason, 16, "DISABLED");
      } else {
        int mc = parse_menu_ids_json(row[2], out, max);
        if (out_count) *out_count = mc;
        ok = true;
      }
    }
    mysql_free_result(res);
  } else {
    if (reason) snprintf(reason, 16, "NOT_EXIST");
  }
  db_unlock();
  return ok;
}

int db_package_menu_ids(long package_id, long *out, int max) {
  char sql[256];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT menu_ids FROM sys_tenant_package WHERE package_id=%ld AND del_flag='0' LIMIT 1", package_id);
  int mc = -1;
  MYSQL_RES *res = tn_query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) mc = parse_menu_ids_json(row[0], out, max);
    mysql_free_result(res);
  }
  db_unlock();
  return mc;
}

// ========================================================================
// 租户 sys_tenant
// ========================================================================

char *db_tenant_list_json(const char *name, const char *status, int page_num, int page_size) {
  char where[1024];
  int woff = 0;
  db_lock();
  woff += snprintf(where + woff, sizeof(where) - woff, "del_flag='0'");
  if (name && name[0]) {
    char *esc = db_escape_dup(name);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND name LIKE '%%%s%%'", esc);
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

  long total = 0;
  char csql[1200];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM sys_tenant WHERE %s", where);
  MYSQL_RES *cres = tn_query(csql);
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
    "SELECT tenant_id, name, contact_name, contact_mobile, website, contact_user_id, status, package_id, "
    "expire_time, account_count, create_time, create_by, remark "
    "FROM sys_tenant WHERE %s ORDER BY create_time ASC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = tn_query(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "tenantId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "contactName", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "contactMobile", row[3] ? row[3] : "");
      if (row[4]) cJSON_AddStringToObject(o, "website", row[4]); else cJSON_AddNullToObject(o, "website");
      if (row[5]) cJSON_AddNumberToObject(o, "contactUserId", (double)atol(row[5])); else cJSON_AddNullToObject(o, "contactUserId");
      cJSON_AddStringToObject(o, "status", row[6] ? row[6] : "");
      cJSON_AddNumberToObject(o, "packageId", row[7] ? (double)atol(row[7]) : 0);
      if (row[8]) cJSON_AddStringToObject(o, "expireTime", row[8]); else cJSON_AddNullToObject(o, "expireTime");
      cJSON_AddNumberToObject(o, "accountCount", row[9] ? (double)atol(row[9]) : 0);
      cJSON_AddStringToObject(o, "createTime", row[10] ? row[10] : "");
      cJSON_AddStringToObject(o, "createBy", row[11] ? row[11] : "");
      cJSON_AddStringToObject(o, "remark", row[12] ? row[12] : "");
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

char *db_tenant_one_json(long tenant_id) {
  char sql[512];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT tenant_id, name, contact_name, contact_mobile, website, contact_user_id, status, package_id, "
    "expire_time, account_count, create_time, create_by, remark "
    "FROM sys_tenant WHERE tenant_id=%ld AND del_flag='0' LIMIT 1", tenant_id);
  cJSON *o = NULL;
  MYSQL_RES *res = tn_query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "tenantId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "contactName", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "contactMobile", row[3] ? row[3] : "");
      if (row[4]) cJSON_AddStringToObject(o, "website", row[4]); else cJSON_AddNullToObject(o, "website");
      if (row[5]) cJSON_AddNumberToObject(o, "contactUserId", (double)atol(row[5])); else cJSON_AddNullToObject(o, "contactUserId");
      cJSON_AddStringToObject(o, "status", row[6] ? row[6] : "");
      cJSON_AddNumberToObject(o, "packageId", row[7] ? (double)atol(row[7]) : 0);
      if (row[8]) cJSON_AddStringToObject(o, "expireTime", row[8]); else cJSON_AddNullToObject(o, "expireTime");
      cJSON_AddNumberToObject(o, "accountCount", row[9] ? (double)atol(row[9]) : 0);
      cJSON_AddStringToObject(o, "createTime", row[10] ? row[10] : "");
      cJSON_AddStringToObject(o, "createBy", row[11] ? row[11] : "");
      cJSON_AddStringToObject(o, "remark", row[12] ? row[12] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

char *db_tenant_simple_list_json(void) {
  db_lock();
  cJSON *arr = cJSON_CreateArray();
  MYSQL_RES *res = tn_query(
    "SELECT tenant_id, name FROM sys_tenant WHERE del_flag='0' AND status='0' ORDER BY create_time ASC");
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "tenantId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddItemToArray(arr, o);
    }
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

long db_tenant_id_by_website(const char *website) {
  if (!website || !website[0]) return -1;
  long id = -1;
  db_lock();
  char *esc = db_escape_dup(website);
  if (esc) {
    char sql[512];
    snprintf(sql, sizeof(sql),
      "SELECT tenant_id FROM sys_tenant WHERE website='%s' AND del_flag='0' AND status='0' ORDER BY tenant_id ASC LIMIT 1", esc);
    MYSQL_RES *res = tn_query(sql);
    if (res) {
      MYSQL_ROW row = mysql_fetch_row(res);
      if (row && row[0]) id = atol(row[0]);
      mysql_free_result(res);
    }
    free(esc);
  }
  db_unlock();
  return id;
}

long db_tenant_id_by_name(const char *name) {
  if (!name || !name[0]) return -1;
  long id = -1;
  db_lock();
  char *esc = db_escape_dup(name);
  if (esc) {
    char sql[512];
    snprintf(sql, sizeof(sql),
      "SELECT tenant_id FROM sys_tenant WHERE name='%s' AND del_flag='0' AND status='0' LIMIT 1", esc);
    MYSQL_RES *res = tn_query(sql);
    if (res) {
      MYSQL_ROW row = mysql_fetch_row(res);
      if (row && row[0]) id = atol(row[0]);
      mysql_free_result(res);
    }
    free(esc);
  }
  db_unlock();
  return id;
}

const char *db_tenant_valid(long tenant_id) {
  if (tenant_id == TENANT_SYSTEM_PACKAGE_ID) return NULL;  // 系统租户恒合法
  const char *err = "TENANT_NOT_EXIST";
  db_lock();
  char sql[256];
  snprintf(sql, sizeof(sql),
    "SELECT status, expire_time FROM sys_tenant WHERE tenant_id=%ld AND del_flag='0' LIMIT 1", tenant_id);
  MYSQL_RES *res = tn_query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      const char *status = row[0] ? row[0] : "0";
      const char *expire = row[1];  // datetime 串(UTC) 或 NULL
      if (strcmp(status, "1") == 0) err = "TENANT_DISABLED";
      else if (expire && expire[0]) {
        // expire_time(UTC) < now(UTC) → 过期。进程恒 UTC，字符串字典序比较等价时刻比较
        char now[20];
        time_t t = time(NULL);
        struct tm g; gmtime_r(&t, &g);
        strftime(now, sizeof(now), "%Y-%m-%d %H:%M:%S", &g);
        err = (strcmp(expire, now) < 0) ? "TENANT_EXPIRED" : NULL;
      } else err = NULL;
    }
    mysql_free_result(res);
  }
  db_unlock();
  return err;
}

long db_tenant_user_count(long tenant_id) {
  long n = 0;
  db_lock();
  char sql[160];
  snprintf(sql, sizeof(sql),
    "SELECT COUNT(*) FROM sys_user WHERE tenant_id=%ld AND del_flag='0'", tenant_id);
  MYSQL_RES *res = tn_query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0]) n = atol(row[0]);
    mysql_free_result(res);
  }
  db_unlock();
  return n;
}

long db_tenant_account_limit(long tenant_id) {
  long limit = 0;
  db_lock();
  char sql[160];
  snprintf(sql, sizeof(sql),
    "SELECT account_count FROM sys_tenant WHERE tenant_id=%ld AND del_flag='0' LIMIT 1", tenant_id);
  MYSQL_RES *res = tn_query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0]) limit = atol(row[0]);
    mysql_free_result(res);
  }
  db_unlock();
  return limit;
}

long db_tenant_count_by_package(long package_id) {
  char sql[256];
  long n = 0;
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT COUNT(*) FROM sys_tenant WHERE package_id=%ld AND del_flag='0'", package_id);
  MYSQL_RES *res = tn_query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0]) n = atol(row[0]);
    mysql_free_result(res);
  }
  db_unlock();
  return n;
}

// 租户名是否已存在（内部不持锁版本）
static bool tenant_name_exists_locked(const char *name, long exclude_id) {
  char *esc = db_escape_dup(name ? name : "");
  if (!esc) return false;
  char sql[512];
  snprintf(sql, sizeof(sql), "SELECT tenant_id FROM sys_tenant WHERE name='%s' AND del_flag='0'", esc);
  free(esc);
  bool dup = false;
  MYSQL_RES *res = tn_query(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      if (row[0] && atol(row[0]) != exclude_id) { dup = true; break; }
    }
    mysql_free_result(res);
  }
  return dup;
}

// 绑定域名是否已占用（内部不持锁版本；空域名跳过）
static bool tenant_website_exists_locked(const char *website, long exclude_id) {
  if (!website || !website[0]) return false;
  char *esc = db_escape_dup(website);
  if (!esc) return false;
  char sql[512];
  snprintf(sql, sizeof(sql), "SELECT tenant_id FROM sys_tenant WHERE website='%s' AND del_flag='0'", esc);
  free(esc);
  bool dup = false;
  MYSQL_RES *res = tn_query(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      if (row[0] && atol(row[0]) != exclude_id) { dup = true; break; }
    }
    mysql_free_result(res);
  }
  return dup;
}

bool db_tenant_name_exists(const char *name, long exclude_id) {
  db_lock();
  bool dup = tenant_name_exists_locked(name, exclude_id);
  db_unlock();
  return dup;
}

bool db_tenant_website_exists(const char *website, long exclude_id) {
  db_lock();
  bool dup = tenant_website_exists_locked(website, exclude_id);
  db_unlock();
  return dup;
}

// 过滤 menu_ids：只保留 sys_menu 中存在的菜单（对齐 NestJS menuService.listByIdArr）。返回过滤后数量
// 调用方持锁
static int filter_existing_menus(const long *menu_ids, int menu_count, long *out, int max) {
  int n = 0;
  if (menu_count <= 0) return 0;
  char in_clause[8192];
  build_in_clause(in_clause, sizeof(in_clause), menu_ids, menu_count);
  char sql[8400];
  snprintf(sql, sizeof(sql), "SELECT menu_id FROM sys_menu WHERE menu_id IN %s", in_clause);
  MYSQL_RES *res = tn_query(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && n < max) {
      if (row[0]) out[n++] = atol(row[0]);
    }
    mysql_free_result(res);
  }
  return n;
}

db_result_t db_tenant_create(const char *name, const char *contact_name, const char *contact_mobile,
                             const char *website, const char *status, long package_id,
                             const char *expire_time, long account_count,
                             const char *admin_username, const char *admin_password_hash,
                             const char *create_by, const long *menu_ids, int menu_count) {
  db_result_t res = { 0 };
  char now[32]; utc_now(now, sizeof(now));
  db_lock();
  // 重复校验
  if (tenant_name_exists_locked(name, 0)) { db_unlock(); snprintf(res.err, sizeof(res.err), "租户名已存在，请更换"); return res; }
  if (tenant_website_exists_locked(website, 0)) { db_unlock(); snprintf(res.err, sizeof(res.err), "该域名已被其他租户绑定，请更换"); return res; }

  const char *e_status = (status && strcmp(status, "1") == 0) ? "1" : "0";
  char *e_name = db_escape_dup(name ? name : "");
  char *e_cname = db_escape_dup(contact_name ? contact_name : "");
  char *e_cmobile = db_escape_dup(contact_mobile ? contact_mobile : "");
  char *e_by = db_escape_dup(create_by ? create_by : "");
  char *e_uname = db_escape_dup(admin_username ? admin_username : "");
  char *e_phash = db_escape_dup(admin_password_hash ? admin_password_hash : "");
  // website / expire_time 可空：NULL 字面或转义值
  char web_val[160];
  char *e_web = (website && website[0]) ? db_escape_dup(website) : NULL;
  char exp_val[80];
  char *e_exp = (expire_time && expire_time[0]) ? db_escape_dup(expire_time) : NULL;
  // OOM 检查：任一用户输入转义失败（或带值却转义失败）则放弃整次创建
  if (!e_name || !e_cname || !e_cmobile || !e_by || !e_uname || !e_phash
      || (website && website[0] && !e_web) || (expire_time && expire_time[0] && !e_exp)) {
    free(e_name); free(e_cname); free(e_cmobile); free(e_by); free(e_uname); free(e_phash); free(e_web); free(e_exp);
    db_unlock(); snprintf(res.err, sizeof(res.err), "新增租户失败"); return res;
  }
  if (e_web) snprintf(web_val, sizeof(web_val), "'%s'", e_web);
  else snprintf(web_val, sizeof(web_val), "NULL");
  if (e_exp) snprintf(exp_val, sizeof(exp_val), "'%s'", e_exp);
  else snprintf(exp_val, sizeof(exp_val), "NULL");
  free(e_web); free(e_exp);

  if (!tn_exec("START TRANSACTION", NULL, false)) {
    free(e_name); free(e_cname); free(e_cmobile); free(e_by); free(e_uname); free(e_phash);
    db_unlock(); snprintf(res.err, sizeof(res.err), "新增租户失败"); return res;
  }

  // 1. 建租户记录
  char tsql[2048];
  snprintf(tsql, sizeof(tsql),
    "INSERT INTO sys_tenant (name, contact_name, contact_mobile, website, contact_user_id, status, package_id, "
    "expire_time, account_count, del_flag, create_by, update_by, create_time, update_time, remark) "
    "VALUES ('%s','%s','%s',%s,NULL,'%s',%ld,%s,%ld,'0','%s','%s','%s','%s','')",
    e_name, e_cname, e_cmobile, web_val, e_status, package_id, exp_val, account_count, e_by, e_by, now, now);
  long tenant_id = 0;
  if (!tn_exec(tsql, &tenant_id, true)) {
    tn_exec("ROLLBACK", NULL, false);
    free(e_name); free(e_cname); free(e_cmobile); free(e_by); free(e_uname); free(e_phash);
    db_unlock(); snprintf(res.err, sizeof(res.err), "新增租户失败"); return res;
  }

  // 2. 套餐菜单过滤为有效菜单
  long valid_menus[1024];
  int valid_count = filter_existing_menus(menu_ids, menu_count, valid_menus, 1024);

  // 3. 建租户管理员角色（roleKey=tenant_admin）
  char rsql[1024];
  snprintf(rsql, sizeof(rsql),
    "INSERT INTO sys_role (role_name, role_key, role_sort, data_scope, menu_check_strictly, dept_check_strictly, "
    "status, del_flag, tenant_id, create_by, update_by, create_time, update_time, remark) "
    "VALUES ('租户管理员','tenant_admin',0,'1',1,1,'0','0',%ld,'%s','%s','%s','%s','系统自动生成')",
    tenant_id, e_by, e_by, now, now);
  long role_id = 0;
  if (!tn_exec(rsql, &role_id, true)) {
    tn_exec("ROLLBACK", NULL, false);
    free(e_name); free(e_cname); free(e_cmobile); free(e_by); free(e_uname); free(e_phash);
    db_unlock(); snprintf(res.err, sizeof(res.err), "新增租户失败"); return res;
  }

  // 4. 角色-菜单关联
  if (valid_count > 0) {
    int cap = 64 + valid_count * 24;
    char *isql = malloc(cap);
    int off = snprintf(isql, cap, "INSERT INTO sys_role_menu (role_id, menu_id) VALUES ");
    for (int i = 0; i < valid_count; i++)
      off += snprintf(isql + off, cap - off, "%s(%ld,%ld)", i ? "," : "", role_id, valid_menus[i]);
    bool ok = tn_exec(isql, NULL, false);
    free(isql);
    if (!ok) {
      tn_exec("ROLLBACK", NULL, false);
      free(e_name); free(e_cname); free(e_cmobile); free(e_by); free(e_uname); free(e_phash);
      db_unlock(); snprintf(res.err, sizeof(res.err), "新增租户失败"); return res;
    }
  }

  // 5. 建管理员用户（密码已 bcrypt）
  char usql[1024];
  snprintf(usql, sizeof(usql),
    "INSERT INTO sys_user (user_name, nick_name, user_type, sex, avatar, password, salt, status, del_flag, "
    "login_ip, allow_multi_session, tenant_id, create_by, update_by, create_time, update_time) "
    "VALUES ('%s','%s','00','0','','%s','','0','0','',0,%ld,'%s','%s','%s','%s')",
    e_uname, e_uname, e_phash, tenant_id, e_by, e_by, now, now);
  // 转义串已全部写入 SQL，后续步骤只用 id/now，统一释放
  free(e_name); free(e_cname); free(e_cmobile); free(e_uname); free(e_phash);
  long user_id = 0;
  if (!tn_exec(usql, &user_id, true)) { tn_exec("ROLLBACK", NULL, false); free(e_by); db_unlock(); snprintf(res.err, sizeof(res.err), "新增租户失败"); return res; }

  // 6. 用户-角色关联
  char ursql[128];
  snprintf(ursql, sizeof(ursql), "INSERT INTO sys_user_role (user_id, role_id) VALUES (%ld,%ld)", user_id, role_id);
  if (!tn_exec(ursql, NULL, false)) { tn_exec("ROLLBACK", NULL, false); free(e_by); db_unlock(); snprintf(res.err, sizeof(res.err), "新增租户失败"); return res; }

  // 7. 回填 contact_user_id
  char bsql[256];
  snprintf(bsql, sizeof(bsql),
    "UPDATE sys_tenant SET contact_user_id=%ld, update_time='%s' WHERE tenant_id=%ld", user_id, now, tenant_id);
  tn_exec(bsql, NULL, false);
  free(e_by);

  tn_exec("COMMIT", NULL, false);
  db_unlock();
  res.ok = true;
  res.affected = tenant_id;
  return res;
}

db_result_t db_tenant_update(long tenant_id, const char *name, const char *contact_name, const char *contact_mobile,
                             const char *website, const char *status, long package_id,
                             const char *expire_time, long account_count, const char *update_by,
                             int *package_changed, int *is_system) {
  db_result_t res = { 0 };
  if (package_changed) *package_changed = 0;
  if (is_system) *is_system = 0;
  char now[32]; utc_now(now, sizeof(now));
  db_lock();
  // 读旧记录（存在性 + 系统租户保护 + 旧 package_id）
  char qsql[256];
  snprintf(qsql, sizeof(qsql), "SELECT package_id FROM sys_tenant WHERE tenant_id=%ld AND del_flag='0' LIMIT 1", tenant_id);
  long old_pkg = -1;
  MYSQL_RES *qres = tn_query(qsql);
  if (qres) {
    MYSQL_ROW row = mysql_fetch_row(qres);
    if (row && row[0]) old_pkg = atol(row[0]);
    mysql_free_result(qres);
  }
  if (old_pkg < 0) { db_unlock(); snprintf(res.err, sizeof(res.err), "租户不存在"); return res; }
  if (old_pkg == TENANT_SYSTEM_PACKAGE_ID) { db_unlock(); if (is_system) *is_system = 1; snprintf(res.err, sizeof(res.err), "系统租户不允许修改"); return res; }
  if (tenant_name_exists_locked(name, tenant_id)) { db_unlock(); snprintf(res.err, sizeof(res.err), "租户名已存在，请更换"); return res; }
  if (tenant_website_exists_locked(website, tenant_id)) { db_unlock(); snprintf(res.err, sizeof(res.err), "该域名已被其他租户绑定，请更换"); return res; }

  const char *e_status = (status && strcmp(status, "1") == 0) ? "1" : "0";
  char *e_name = db_escape_dup(name ? name : "");
  char *e_cname = db_escape_dup(contact_name ? contact_name : "");
  char *e_cmobile = db_escape_dup(contact_mobile ? contact_mobile : "");
  char *e_by = db_escape_dup(update_by ? update_by : "");
  char web_val[160];
  char *e_web = (website && website[0]) ? db_escape_dup(website) : NULL;
  char exp_val[80];
  char *e_exp = (expire_time && expire_time[0]) ? db_escape_dup(expire_time) : NULL;
  if (!e_name || !e_cname || !e_cmobile || !e_by
      || (website && website[0] && !e_web) || (expire_time && expire_time[0] && !e_exp)) {
    free(e_name); free(e_cname); free(e_cmobile); free(e_by); free(e_web); free(e_exp);
    db_unlock(); snprintf(res.err, sizeof(res.err), "编辑租户失败"); return res;
  }
  if (e_web) snprintf(web_val, sizeof(web_val), "'%s'", e_web);
  else snprintf(web_val, sizeof(web_val), "NULL");
  if (e_exp) snprintf(exp_val, sizeof(exp_val), "'%s'", e_exp);
  else snprintf(exp_val, sizeof(exp_val), "NULL");
  free(e_web); free(e_exp);

  char sql[2048];
  snprintf(sql, sizeof(sql),
    "UPDATE sys_tenant SET name='%s', contact_name='%s', contact_mobile='%s', website=%s, status='%s', "
    "package_id=%ld, expire_time=%s, account_count=%ld, update_by='%s', update_time='%s' WHERE tenant_id=%ld",
    e_name, e_cname, e_cmobile, web_val, e_status, package_id, exp_val, account_count, e_by, now, tenant_id);
  bool ok = tn_exec(sql, NULL, false);
  free(e_name); free(e_cname); free(e_cmobile); free(e_by);
  db_unlock();
  res.ok = ok;
  if (!ok) { snprintf(res.err, sizeof(res.err), "编辑租户失败"); return res; }
  if (package_changed) *package_changed = (old_pkg != package_id) ? 1 : 0;
  return res;
}

db_result_t db_tenant_delete(const long *tenant_ids, int count, const char *update_by) {
  db_result_t res = { 0 };
  if (count <= 0) { res.ok = true; return res; }
  char now[32]; utc_now(now, sizeof(now));
  db_lock();
  // 系统租户保护：逐个校验 package_id
  for (int i = 0; i < count; i++) {
    char qsql[256];
    snprintf(qsql, sizeof(qsql), "SELECT package_id FROM sys_tenant WHERE tenant_id=%ld AND del_flag='0' LIMIT 1", tenant_ids[i]);
    long pkg = -1;
    MYSQL_RES *qres = tn_query(qsql);
    if (qres) {
      MYSQL_ROW row = mysql_fetch_row(qres);
      if (row && row[0]) pkg = atol(row[0]);
      mysql_free_result(qres);
    }
    if (pkg == TENANT_SYSTEM_PACKAGE_ID) { db_unlock(); snprintf(res.err, sizeof(res.err), "系统租户不允许删除"); return res; }
  }
  char in_clause[2048];
  char *e_by = db_escape_dup(update_by ? update_by : "");
  if (!e_by) { db_unlock(); snprintf(res.err, sizeof(res.err), "删除租户失败"); return res; }
  build_in_clause(in_clause, sizeof(in_clause), tenant_ids, count);
  char sql[2400];
  snprintf(sql, sizeof(sql),
    "UPDATE sys_tenant SET del_flag='2', update_by='%s', update_time='%s' WHERE tenant_id IN %s",
    e_by, now, in_clause);
  long affected = 0;
  bool ok = tn_exec(sql, &affected, false);
  free(e_by);
  db_unlock();
  res.ok = ok;
  res.affected = affected;
  if (!ok) snprintf(res.err, sizeof(res.err), "删除租户失败");
  return res;
}

// 单租户角色菜单级联（对齐 NestJS updateTenantRoleMenu）。调用方持锁
static void tenant_update_role_menu_locked(long tenant_id, const long *valid_menus, int valid_count) {
  // 取该租户下所有未删角色
  char qsql[256];
  snprintf(qsql, sizeof(qsql), "SELECT role_id, role_key FROM sys_role WHERE tenant_id=%ld AND del_flag='0'", tenant_id);
  // 先收集（避免边遍历边写）
  long role_ids[512];
  int role_keys_admin[512];
  int rn = 0;
  MYSQL_RES *res = tn_query(qsql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && rn < 512) {
      role_ids[rn] = row[0] ? atol(row[0]) : 0;
      role_keys_admin[rn] = (row[1] && strcmp(row[1], "tenant_admin") == 0) ? 1 : 0;
      rn++;
    }
    mysql_free_result(res);
  }
  char now[32]; utc_now(now, sizeof(now));
  for (int i = 0; i < rn; i++) {
    long rid = role_ids[i];
    long new_menus[1024];
    int new_count = 0;
    if (role_keys_admin[i]) {
      // 管理员角色：替换为套餐全部菜单
      for (int j = 0; j < valid_count && new_count < 1024; j++) new_menus[new_count++] = valid_menus[j];
    } else {
      // 其他角色：与套餐菜单取交集
      char msql[256];
      snprintf(msql, sizeof(msql), "SELECT menu_id FROM sys_role_menu WHERE role_id=%ld", rid);
      MYSQL_RES *mres = tn_query(msql);
      if (mres) {
        MYSQL_ROW mrow;
        while ((mrow = mysql_fetch_row(mres)) != NULL && new_count < 1024) {
          long mid = mrow[0] ? atol(mrow[0]) : 0;
          int allowed = 0;
          for (int k = 0; k < valid_count; k++) if (valid_menus[k] == mid) { allowed = 1; break; }
          if (allowed) new_menus[new_count++] = mid;
        }
        mysql_free_result(mres);
      }
    }
    char dsql[128];
    snprintf(dsql, sizeof(dsql), "DELETE FROM sys_role_menu WHERE role_id=%ld", rid);
    tn_exec(dsql, NULL, false);
    if (new_count > 0) {
      int cap = 64 + new_count * 24;
      char *isql = malloc(cap);
      int off = snprintf(isql, cap, "INSERT INTO sys_role_menu (role_id, menu_id) VALUES ");
      for (int j = 0; j < new_count; j++)
        off += snprintf(isql + off, cap - off, "%s(%ld,%ld)", j ? "," : "", rid, new_menus[j]);
      tn_exec(isql, NULL, false);
      free(isql);
    }
    char usql[160];
    snprintf(usql, sizeof(usql), "UPDATE sys_role SET update_time='%s' WHERE role_id=%ld", now, rid);
    tn_exec(usql, NULL, false);
  }
}

void db_tenant_update_role_menu(long tenant_id, const long *menu_ids, int menu_count) {
  db_lock();
  long valid_menus[1024];
  int valid_count = filter_existing_menus(menu_ids, menu_count, valid_menus, 1024);
  tenant_update_role_menu_locked(tenant_id, valid_menus, valid_count);
  db_unlock();
}

void db_tenant_on_package_menu_change(long package_id, const long *menu_ids, int menu_count) {
  db_lock();
  // 取所有用该套餐的租户
  char qsql[256];
  snprintf(qsql, sizeof(qsql), "SELECT tenant_id FROM sys_tenant WHERE package_id=%ld AND del_flag='0'", package_id);
  long tenant_ids[1024];
  int tn = 0;
  MYSQL_RES *res = tn_query(qsql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && tn < 1024) {
      if (row[0]) tenant_ids[tn++] = atol(row[0]);
    }
    mysql_free_result(res);
  }
  long valid_menus[1024];
  int valid_count = filter_existing_menus(menu_ids, menu_count, valid_menus, 1024);
  for (int i = 0; i < tn; i++) tenant_update_role_menu_locked(tenant_ids[i], valid_menus, valid_count);
  db_unlock();
}

bool db_sys_config_value(const char *config_key, char *out, int out_size) {
  if (!config_key || !config_key[0]) return false;
  char sql[512];
  bool found = false;
  out[0] = '\0';
  db_lock();
  char *esc = db_escape_dup(config_key);
  if (!esc) { db_unlock(); return false; }
  snprintf(sql, sizeof(sql), "SELECT config_value FROM sys_config WHERE config_key='%s' LIMIT 1", esc);
  free(esc);
  MYSQL_RES *res = tn_query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0]) { snprintf(out, out_size, "%s", row[0]); found = true; }
    mysql_free_result(res);
  }
  db_unlock();
  return found;
}
