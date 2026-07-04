// sys_config CRUD 查询实现（db_config.h 中 config 段声明的落地）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 列名/逻辑逐字对齐 NestJS sys_config.service.ts；config 无软删（硬删），无租户列
#include "modules/system/db_config.h"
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
    log_error("db_config", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，返回受影响行数；失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_config", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
    return -1;
  }
  return (int)mysql_affected_rows(c);
}

// UTC now 字符串 "YYYY-MM-DD HH:MM:SS"（进程 TZ=UTC，见 env_load）
static void utc_now(char *out, int size) {
  time_t t = time(NULL);
  struct tm tmv;
  gmtime_r(&t, &tmv);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tmv);
}

// ========== 列表 ==========

char *db_config_list_json(const char *config_name, const char *config_key, const char *config_type,
                          const char *begin_utc, const char *end_utc, int page_num, int page_size) {
  db_lock();
  char *esc_name = NULL, *esc_key = NULL, *esc_type = NULL, *esc_begin = NULL, *esc_end = NULL;
  if (config_name && config_name[0]) esc_name = db_escape_dup(config_name);
  if (config_key && config_key[0]) esc_key = db_escape_dup(config_key);
  if (config_type && config_type[0]) esc_type = db_escape_dup(config_type);
  if (begin_utc && begin_utc[0]) esc_begin = db_escape_dup(begin_utc);
  if (end_utc && end_utc[0]) esc_end = db_escape_dup(end_utc);

  char where[1280];
  int wo = snprintf(where, sizeof(where), " WHERE 1=1");
  if (esc_name) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND config_name LIKE '%%%s%%'", esc_name); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (esc_key) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND config_key LIKE '%%%s%%'", esc_key); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (esc_type) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND config_type = '%s'", esc_type); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (esc_begin) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND create_time >= '%s'", esc_begin); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (esc_end) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND create_time <= '%s'", esc_end); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  free(esc_name); free(esc_key); free(esc_type); free(esc_begin); free(esc_end);

  char sql[2048];
  long total = 0;
  snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM sys_config%s", where);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0]) total = atol(row[0]);
    mysql_free_result(res);
  }

  int so = snprintf(sql, sizeof(sql),
    "SELECT config_id, config_name, config_key, config_value, config_type, create_time, "
    "update_time, create_by, update_by, remark FROM sys_config%s ORDER BY config_id ASC", where);
  if (page_size > 0) {
    long skip = (long)(page_num > 0 ? page_num - 1 : 0) * page_size;
    snprintf(sql + so, sizeof(sql) - so, " LIMIT %ld, %d", skip, page_size);
  }
  cJSON *rows = cJSON_CreateArray();
  res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "configId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "configName", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "configKey", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "configValue", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "configType", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "createTime", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "updateTime", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "createBy", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "updateBy", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "remark", row[9] ? row[9] : "");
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

// ========== 单条 ==========

char *db_config_one_json(long config_id) {
  char sql[256];
  snprintf(sql, sizeof(sql),
    "SELECT config_id, config_name, config_key, config_value, config_type, create_time, "
    "update_time, create_by, update_by, remark FROM sys_config WHERE config_id=%ld", config_id);
  db_lock();
  MYSQL_RES *res = q(sql);
  cJSON *o = NULL;
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "configId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "configName", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "configKey", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "configValue", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "configType", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "createTime", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "updateTime", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "createBy", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "updateBy", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "remark", row[9] ? row[9] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

char *db_config_value_by_key(const char *config_key, char *out, int out_size) {
  out[0] = '\0';
  if (!config_key || !config_key[0]) return out;
  db_lock();
  char *esc = db_escape_dup(config_key);
  if (!esc) { db_unlock(); return out; }
  char sql[512];
  snprintf(sql, sizeof(sql), "SELECT config_value FROM sys_config WHERE config_key='%s' LIMIT 1", esc);
  free(esc);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0]) snprintf(out, out_size, "%s", row[0]);
    mysql_free_result(res);
  }
  db_unlock();
  return out;
}

bool db_config_key_exists(const char *config_key, long exclude_id) {
  if (!config_key || !config_key[0]) return false;
  db_lock();
  char *esc = db_escape_dup(config_key);
  if (!esc) { db_unlock(); return false; }
  char sql[512];
  int off = snprintf(sql, sizeof(sql), "SELECT 1 FROM sys_config WHERE config_key='%s'", esc);
  free(esc);
  // 钳制 off：esc 不限长，snprintf 返回「本应写入」长度，超长时防后续 sizeof-off 下溢越界
  if (off < 0) off = 0;
  if (off >= (int)sizeof(sql)) off = (int)sizeof(sql) - 1;
  if (exclude_id > 0) {
    int _n = snprintf(sql + off, sizeof(sql) - off, " AND config_id != %ld", exclude_id);
    if (_n > 0) { off += _n; if (off >= (int)sizeof(sql)) off = (int)sizeof(sql) - 1; }
  }
  snprintf(sql + off, sizeof(sql) - off, " LIMIT 1");
  bool exists = false;
  MYSQL_RES *res = q(sql);
  if (res) {
    if (mysql_fetch_row(res)) exists = true;
    mysql_free_result(res);
  }
  db_unlock();
  return exists;
}

// ========== 新增/编辑 ==========

db_result_t db_config_add_or_update(long config_id, const char *config_name, const char *config_key,
                                    const char *config_value, const char *config_type,
                                    const char *remark, const char *cu_by, bool is_update,
                                    char *out_old_key, int old_key_size) {
  db_result_t out = { 0 };
  if (out_old_key) out_old_key[0] = '\0';
  db_lock();

  char now[32];
  utc_now(now, sizeof(now));
  char *name_esc = db_escape_dup(config_name ? config_name : "");
  char *key_esc = db_escape_dup(config_key ? config_key : "");
  char *val_esc = db_escape_dup(config_value ? config_value : "");
  char *remark_esc = db_escape_dup(remark ? remark : "");
  char *by_esc = db_escape_dup(cu_by ? cu_by : "");
  char *type_esc = db_escape_dup((config_type && config_type[0]) ? config_type : "N");
  if (!name_esc || !key_esc || !val_esc || !remark_esc || !by_esc || !type_esc) {
    free(name_esc); free(key_esc); free(val_esc); free(remark_esc); free(by_esc); free(type_esc);
    snprintf(out.err, sizeof(out.err), is_update ? "更新失败" : "新增失败");
    db_unlock();
    return out;
  }

  char sql[3072];
  if (is_update) {
    // 取编辑前旧 configKey（用于缓存失效旧键）
    if (out_old_key) {
      char osql[128];
      snprintf(osql, sizeof(osql), "SELECT config_key FROM sys_config WHERE config_id=%ld", config_id);
      MYSQL_RES *ores = q(osql);
      if (ores) {
        MYSQL_ROW orow = mysql_fetch_row(ores);
        if (orow && orow[0]) snprintf(out_old_key, old_key_size, "%s", orow[0]);
        mysql_free_result(ores);
      }
    }
    snprintf(sql, sizeof(sql),
      "UPDATE sys_config SET config_name='%s', config_key='%s', config_value='%s', config_type='%s', "
      "remark='%s', update_by='%s', update_time='%s' WHERE config_id=%ld",
      name_esc, key_esc, val_esc, type_esc, remark_esc, by_esc, now, config_id);
    if (exec_sql(sql) < 0) {
      free(name_esc); free(key_esc); free(val_esc); free(remark_esc); free(by_esc); free(type_esc);
      snprintf(out.err, sizeof(out.err), "更新失败");
      db_unlock();
      return out;
    }
    out.affected = config_id;
  } else {
    snprintf(sql, sizeof(sql),
      "INSERT INTO sys_config (config_name, config_key, config_value, config_type, remark, "
      "create_by, update_by, create_time, update_time) "
      "VALUES ('%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s')",
      name_esc, key_esc, val_esc, type_esc, remark_esc, by_esc, by_esc, now, now);
    if (exec_sql(sql) < 0) {
      free(name_esc); free(key_esc); free(val_esc); free(remark_esc); free(by_esc); free(type_esc);
      snprintf(out.err, sizeof(out.err), "新增失败");
      db_unlock();
      return out;
    }
    out.affected = (long)mysql_insert_id(db_conn());
  }
  free(name_esc); free(key_esc); free(val_esc); free(remark_esc); free(by_esc); free(type_esc);
  db_unlock();
  out.ok = true;
  return out;
}

int db_config_delete(const long *ids, int count, char out_keys[][128], int max) {
  if (count <= 0) return 0;
  db_lock();
  // 拼 IN(...) 列表（程序数据，无需转义）
  char in_list[2048];
  int io = 0;
  for (int i = 0; i < count; i++) {
    int _n = snprintf(in_list + io, sizeof(in_list) - io, "%s%ld", i ? "," : "", ids[i]);
    if (_n > 0) { io += _n; if (io >= (int)sizeof(in_list)) { io = (int)sizeof(in_list) - 1; break; } }
  }
  // 先取命中行 configKey（供缓存失效）
  int nkeys = 0;
  char sql[2560];
  snprintf(sql, sizeof(sql), "SELECT config_key FROM sys_config WHERE config_id IN (%s)", in_list);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && nkeys < max) {
      snprintf(out_keys[nkeys++], 128, "%s", row[0] ? row[0] : "");
    }
    mysql_free_result(res);
  }
  // 一条 SQL 批量删除
  snprintf(sql, sizeof(sql), "DELETE FROM sys_config WHERE config_id IN (%s)", in_list);
  exec_sql(sql);
  db_unlock();
  return nkeys;
}
