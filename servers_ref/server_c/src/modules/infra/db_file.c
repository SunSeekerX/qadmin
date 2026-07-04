// 文件存储配置 + 文件记录 DB 层实现（db_file.h 落地）
// 逐字对齐 NestJS infra/file.service.ts + server_cpp FileService.cc
// 与 db.c 共用同一连接 + 锁（db_internal.h）；用户输入一律 db_escape 转义防注入
#include "modules/infra/db_file.h"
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
    log_error("db_file", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT（调用方持锁），失败返回 -1，否则影响行数
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_file", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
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

// 拼 id 列表（程序数据，无需转义）
static int join_ids(const long *ids, int count, char *out, int size) {
  int off = 0;
  for (int i = 0; i < count; i++) {
    off += snprintf(out + off, size - off, "%s%ld", i ? "," : "", ids[i]);
    if (off >= size) break;
  }
  return off;
}

// ========== 主配置 ==========

file_master_config_t db_file_master_config(void) {
  file_master_config_t m = { 0, "", NULL, false };
  db_lock();
  MYSQL_RES *res = q("SELECT id, storage, config FROM file_config WHERE master = '1' LIMIT 1");
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      m.id = row[0] ? atol(row[0]) : 0;
      cpy(m.storage, row[1] ? row[1] : "local", sizeof(m.storage));
      m.config_json = strdup(row[2] ? row[2] : "{}");
      m.found = true;
    }
    mysql_free_result(res);
  }
  db_unlock();
  return m;
}

db_result_t db_file_insert_record(long config_id, const char *name, const char *path,
                                  const char *url, const char *type, long size) {
  db_result_t r = { false, 0, "" };
  char now[32];
  utc_now(now, sizeof(now));
  db_lock();
  char *e_name = db_escape_dup(name ? name : "");
  char *e_path = db_escape_dup(path ? path : "");
  char *e_type = db_escape_dup(type ? type : "");
  char e_now[64] = "";
  db_escape(e_now, now);
  if (!e_name || !e_path || !e_type) {
    db_unlock();
    free(e_name); free(e_path); free(e_type);
    snprintf(r.err, sizeof(r.err), "文件记录写入失败");
    return r;
  }
  size_t url_len = url ? strlen(url) : 0;
  char *e_url = malloc(url_len * 2 + 1);
  db_escape(e_url, url ? url : "");

  size_t cap = url_len * 2 + 2048;
  char *sql = malloc(cap);
  snprintf(sql, cap,
    "INSERT INTO file (config_id, name, path, url, type, size, create_by, update_by, remark, create_time, update_time) "
    "VALUES (%ld, '%s', '%s', '%s', '%s', %ld, '', '', '', '%s', '%s')",
    config_id, e_name, e_path, e_url, e_type, size, e_now, e_now);
  int aff = exec_sql(sql);
  if (aff >= 0) {
    r.ok = true;
    r.affected = (long)mysql_insert_id(db_conn());
  } else {
    snprintf(r.err, sizeof(r.err), "文件记录写入失败");
  }
  db_unlock();
  free(e_name); free(e_path); free(e_type); free(e_url); free(sql);
  return r;
}

file_record_t db_file_get_record(long id) {
  file_record_t rec = { "", "", "", "", NULL, false, false };
  db_lock();
  char sql[256];
  snprintf(sql, sizeof(sql), "SELECT name, path, type, config_id FROM file WHERE id = %ld", id);
  long config_id = 0;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      cpy(rec.name, row[0] ? row[0] : "", sizeof(rec.name));
      cpy(rec.path, row[1] ? row[1] : "", sizeof(rec.path));
      cpy(rec.type, row[2] ? row[2] : "", sizeof(rec.type));
      config_id = row[3] ? atol(row[3]) : 0;
      rec.found = true;
    }
    mysql_free_result(res);
  }
  if (rec.found) {
    snprintf(sql, sizeof(sql), "SELECT storage, config FROM file_config WHERE id = %ld", config_id);
    res = q(sql);
    if (res) {
      MYSQL_ROW row = mysql_fetch_row(res);
      if (row) {
        cpy(rec.storage, row[0] ? row[0] : "local", sizeof(rec.storage));
        rec.config_json = strdup(row[1] ? row[1] : "{}");
        rec.config_found = true;
      }
      mysql_free_result(res);
    }
  }
  db_unlock();
  return rec;
}

static cJSON *file_row(MYSQL_ROW row) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
  cJSON_AddNumberToObject(o, "configId", row[1] ? (double)atol(row[1]) : 0);
  cJSON_AddStringToObject(o, "name", row[2] ? row[2] : "");
  cJSON_AddStringToObject(o, "path", row[3] ? row[3] : "");
  cJSON_AddStringToObject(o, "url", row[4] ? row[4] : "");
  cJSON_AddStringToObject(o, "type", row[5] ? row[5] : "");
  cJSON_AddNumberToObject(o, "size", row[6] ? (double)atol(row[6]) : 0);
  cJSON_AddStringToObject(o, "createTime", row[7] ? row[7] : "");
  cJSON_AddStringToObject(o, "updateTime", row[8] ? row[8] : "");
  cJSON_AddStringToObject(o, "createBy", row[9] ? row[9] : "");
  cJSON_AddStringToObject(o, "updateBy", row[10] ? row[10] : "");
  cJSON_AddStringToObject(o, "remark", row[11] ? row[11] : "");
  return o;
}

char *db_file_list_json(const char *name, int page_num, int page_size) {
  db_lock();
  char *e_name = NULL;
  if (name && name[0]) e_name = db_escape_dup(name);
  char where[768];
  int wo = snprintf(where, sizeof(where), " WHERE 1=1");
  if (e_name) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND name LIKE '%%%s%%'", e_name); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  free(e_name);

  char sql[2048];
  long total = 0;
  snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM file%s", where);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW r = mysql_fetch_row(res);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(res);
  }

  int so = snprintf(sql, sizeof(sql),
    "SELECT id, config_id, name, path, url, type, size, create_time, update_time, create_by, update_by, remark "
    "FROM file%s ORDER BY id DESC", where);
  if (page_size > 0) {
    long skip = (long)(page_num > 0 ? page_num - 1 : 0) * page_size;
    snprintf(sql + so, sizeof(sql) - so, " LIMIT %ld, %d", skip, page_size);
  }
  cJSON *rows = cJSON_CreateArray();
  res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) cJSON_AddItemToArray(rows, file_row(row));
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

int db_file_load_del_items(const long *ids, int count, file_del_item_t *out, int max) {
  if (count <= 0) return 0;
  char idlist[4096];
  join_ids(ids, count, idlist, sizeof(idlist));
  db_lock();
  // 取文件 + 其配置（程序关联 config_id），逐项查存储配置（数量少，直接 join 子查询）
  char sql[5120];
  snprintf(sql, sizeof(sql),
    "SELECT f.id, f.config_id, f.path, c.storage, c.config FROM file f "
    "LEFT JOIN file_config c ON f.config_id = c.id WHERE f.id IN (%s)", idlist);
  int n = 0;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && n < max) {
      out[n].id = row[0] ? atol(row[0]) : 0;
      out[n].config_id = row[1] ? atol(row[1]) : 0;
      cpy(out[n].path, row[2] ? row[2] : "", sizeof(out[n].path));
      cpy(out[n].storage, row[3] ? row[3] : "local", sizeof(out[n].storage));
      out[n].config_json = strdup(row[4] ? row[4] : "{}");
      n++;
    }
    mysql_free_result(res);
  }
  db_unlock();
  return n;
}

void db_file_delete_records(const long *ids, int count) {
  if (count <= 0) return;
  char idlist[4096];
  join_ids(ids, count, idlist, sizeof(idlist));
  db_lock();
  char sql[4200];
  snprintf(sql, sizeof(sql), "DELETE FROM file WHERE id IN (%s)", idlist);
  exec_sql(sql);
  db_unlock();
}

// ========== 存储配置 CRUD ==========

db_result_t db_file_config_add(const char *name, const char *storage, const char *config_json,
                               const char *master, const char *user_name) {
  db_result_t r = { false, 0, "" };
  char now[32];
  utc_now(now, sizeof(now));
  db_lock();
  char *e_name = db_escape_dup(name ? name : "");
  char *e_storage = db_escape_dup(storage ? storage : "local");
  char *e_master = db_escape_dup((master && master[0]) ? master : "0");
  char *e_user = db_escape_dup(user_name ? user_name : "");
  char e_now[64] = "";
  db_escape(e_now, now);
  if (!e_name || !e_storage || !e_master || !e_user) {
    db_unlock();
    free(e_name); free(e_storage); free(e_master); free(e_user);
    snprintf(r.err, sizeof(r.err), "新增配置失败");
    return r;
  }
  size_t cfg_len = config_json ? strlen(config_json) : 0;
  char *e_cfg = malloc(cfg_len * 2 + 1);
  db_escape(e_cfg, config_json ? config_json : "{}");

  size_t cap = cfg_len * 2 + 1024;
  char *sql = malloc(cap);
  snprintf(sql, cap,
    "INSERT INTO file_config (name, storage, config, master, create_by, update_by, remark, create_time, update_time) "
    "VALUES ('%s', '%s', '%s', '%s', '%s', '%s', '', '%s', '%s')",
    e_name, e_storage, e_cfg, e_master, e_user, e_user, e_now, e_now);
  int aff = exec_sql(sql);
  db_unlock();
  free(e_name); free(e_storage); free(e_master); free(e_user); free(e_cfg); free(sql);
  if (aff < 0) { snprintf(r.err, sizeof(r.err), "新增配置失败"); return r; }
  r.ok = true;
  return r;
}

char *db_file_config_get_config_json(long id, bool *found) {
  char *out = NULL;
  *found = false;
  db_lock();
  char sql[256];
  snprintf(sql, sizeof(sql), "SELECT config FROM file_config WHERE id = %ld", id);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      out = strdup(row[0] ? row[0] : "{}");
      *found = true;
    }
    mysql_free_result(res);
  }
  db_unlock();
  return out;
}

db_result_t db_file_config_update(long id, const char *name, const char *storage,
                                  const char *config_json, const char *master, const char *user_name) {
  db_result_t r = { false, 0, "" };
  char now[32];
  utc_now(now, sizeof(now));
  db_lock();
  char *e_name = db_escape_dup(name ? name : "");
  char *e_storage = db_escape_dup(storage ? storage : "local");
  char *e_master = db_escape_dup((master && master[0]) ? master : "0");
  char *e_user = db_escape_dup(user_name ? user_name : "");
  char e_now[64] = "";
  db_escape(e_now, now);
  if (!e_name || !e_storage || !e_master || !e_user) {
    db_unlock();
    free(e_name); free(e_storage); free(e_master); free(e_user);
    snprintf(r.err, sizeof(r.err), "更新配置失败");
    return r;
  }
  size_t cfg_len = config_json ? strlen(config_json) : 0;
  char *e_cfg = malloc(cfg_len * 2 + 1);
  db_escape(e_cfg, config_json ? config_json : "{}");

  size_t cap = cfg_len * 2 + 1024;
  char *sql = malloc(cap);
  snprintf(sql, cap,
    "UPDATE file_config SET name = '%s', storage = '%s', config = '%s', master = '%s', "
    "update_by = '%s', update_time = '%s' WHERE id = %ld",
    e_name, e_storage, e_cfg, e_master, e_user, e_now, id);
  int aff = exec_sql(sql);
  db_unlock();
  free(e_name); free(e_storage); free(e_master); free(e_user); free(e_cfg); free(sql);
  if (aff < 0) { snprintf(r.err, sizeof(r.err), "更新配置失败"); return r; }
  r.ok = true;
  r.affected = aff;
  return r;
}

db_result_t db_file_config_set_master(long id, const char *user_name) {
  db_result_t r = { false, 0, "" };
  char now[32];
  utc_now(now, sizeof(now));
  db_lock();
  char sql[256];
  snprintf(sql, sizeof(sql), "SELECT id FROM file_config WHERE id = %ld", id);
  MYSQL_RES *res = q(sql);
  int found = 0;
  if (res) {
    if (mysql_fetch_row(res)) found = 1;
    mysql_free_result(res);
  }
  if (!found) {
    db_unlock();
    snprintf(r.err, sizeof(r.err), "存储配置不存在");
    return r;
  }
  char *e_user = db_escape_dup(user_name ? user_name : "");
  char e_now[64] = "";
  db_escape(e_now, now);
  if (!e_user) {
    db_unlock();
    snprintf(r.err, sizeof(r.err), "存储配置不存在");
    return r;
  }
  // 先全部降级，再升目标为主（两条独立 UPDATE，对齐 NestJS）
  snprintf(sql, sizeof(sql),
    "UPDATE file_config SET master = '0', update_by = '%s', update_time = '%s' WHERE master = '1'", e_user, e_now);
  exec_sql(sql);
  snprintf(sql, sizeof(sql),
    "UPDATE file_config SET master = '1', update_by = '%s', update_time = '%s' WHERE id = %ld", e_user, e_now, id);
  exec_sql(sql);
  db_unlock();
  free(e_user);
  r.ok = true;
  return r;
}

void db_file_config_delete(const long *ids, int count) {
  if (count <= 0) return;
  char idlist[4096];
  join_ids(ids, count, idlist, sizeof(idlist));
  db_lock();
  char sql[4200];
  snprintf(sql, sizeof(sql), "DELETE FROM file_config WHERE id IN (%s)", idlist);
  exec_sql(sql);
  db_unlock();
}

// 密钥子键出参打码（accessKey/secretKey/password），endpoint/bucket/host 等仍可见
static void mask_config(cJSON *config) {
  if (!config || !cJSON_IsObject(config)) return;
  const char *keys[] = { "accessKey", "secretKey", "password" };
  for (int i = 0; i < 3; i++) {
    cJSON *v = cJSON_GetObjectItem(config, keys[i]);
    if (v && cJSON_IsString(v) && v->valuestring[0]) {
      cJSON_ReplaceItemInObject(config, keys[i], cJSON_CreateString("******"));
    }
  }
}

static cJSON *config_row(MYSQL_ROW row, bool mask) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
  cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
  cJSON_AddStringToObject(o, "storage", row[2] ? row[2] : "");
  // config JSON 列：解析为对象（Redis/DB JSON 列是边界，防损坏）
  cJSON *cfg = cJSON_Parse(row[3] ? row[3] : "{}");
  if (!cfg || !cJSON_IsObject(cfg)) {
    if (cfg) cJSON_Delete(cfg);
    cfg = cJSON_CreateObject();
  }
  if (mask) mask_config(cfg);
  cJSON_AddItemToObject(o, "config", cfg);
  cJSON_AddStringToObject(o, "master", row[4] ? row[4] : "");
  cJSON_AddStringToObject(o, "createTime", row[5] ? row[5] : "");
  cJSON_AddStringToObject(o, "updateTime", row[6] ? row[6] : "");
  cJSON_AddStringToObject(o, "createBy", row[7] ? row[7] : "");
  cJSON_AddStringToObject(o, "updateBy", row[8] ? row[8] : "");
  cJSON_AddStringToObject(o, "remark", row[9] ? row[9] : "");
  return o;
}

char *db_file_config_list_json(const char *name, int page_num, int page_size) {
  db_lock();
  char *e_name = NULL;
  if (name && name[0]) e_name = db_escape_dup(name);
  char where[512];
  int wo = snprintf(where, sizeof(where), " WHERE 1=1");
  if (e_name) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND name LIKE '%%%s%%'", e_name); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  free(e_name);

  char sql[2048];
  long total = 0;
  snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM file_config%s", where);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW r = mysql_fetch_row(res);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(res);
  }

  int so = snprintf(sql, sizeof(sql),
    "SELECT id, name, storage, config, master, create_time, update_time, create_by, update_by, remark "
    "FROM file_config%s ORDER BY create_time ASC", where);
  if (page_size > 0) {
    long skip = (long)(page_num > 0 ? page_num - 1 : 0) * page_size;
    snprintf(sql + so, sizeof(sql) - so, " LIMIT %ld, %d", skip, page_size);
  }
  cJSON *rows = cJSON_CreateArray();
  res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) cJSON_AddItemToArray(rows, config_row(row, true));  // 出参打码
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
