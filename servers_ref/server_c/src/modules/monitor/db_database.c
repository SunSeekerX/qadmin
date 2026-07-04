// 数据库浏览实现（db_database.h 声明的落地）。逐字对齐 NestJS mon_database.service.ts
// 防注入三道闸：① 标识符白名单 ② information_schema 存在性校验 ③ 仅用确认存在的真实标识符拼反引号
// 过滤/排序的「值」一律 db_escape 转义；动态列用 mysql_fetch_fields 读取
#include "modules/monitor/db_database.h"
#include "common/db_internal.h"
#include "common/log.h"

#include <mysql/mysql.h>
#include <cjson/cJSON.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DBMON_LIMIT 1000

// 执行 SELECT，返回结果集（调用方 mysql_free_result）。失败打印并返回 NULL。调用方持锁
static MYSQL_RES *q(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_database", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 标识符白名单：^[A-Za-z0-9_]+$（防注入第一道闸，对齐 server_go tableNameRegex）
static int ident_valid(const char *s) {
  if (!s || !s[0]) return 0;
  for (const char *p = s; *p; p++) {
    char c = *p;
    if (!(isalnum((unsigned char)c) || c == '_')) return 0;
  }
  return 1;
}

// 校验表存在（防注入第二道闸）。存在写回真实表名到 out 返回 1；否则 0。调用方持锁
static int validate_table(const char *table_name, char *out, int out_size) {
  if (!ident_valid(table_name)) return 0;
  char *esc = db_escape_dup(table_name);
  if (!esc) return 0;
  char sql[512];
  snprintf(sql, sizeof(sql),
    "SELECT TABLE_NAME FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = '%s'", esc);
  free(esc);
  MYSQL_RES *res = q(sql);
  if (!res) return 0;
  MYSQL_ROW row = mysql_fetch_row(res);
  int ok = 0;
  if (row && row[0]) { snprintf(out, out_size, "%s", row[0]); ok = 1; }
  mysql_free_result(res);
  return ok;
}

// 校验列存在于表（防注入）。存在写回真实列名到 out 返回 1；否则 0。调用方持锁
static int validate_column(const char *table_name, const char *column_name, char *out, int out_size) {
  if (!ident_valid(column_name)) return 0;
  char et[256];
  db_escape(et, table_name);
  char *ec = db_escape_dup(column_name);
  if (!ec) return 0;
  char sql[768];
  snprintf(sql, sizeof(sql),
    "SELECT COLUMN_NAME FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = '%s' AND COLUMN_NAME = '%s'", et, ec);
  free(ec);
  MYSQL_RES *res = q(sql);
  if (!res) return 0;
  MYSQL_ROW row = mysql_fetch_row(res);
  int ok = 0;
  if (row && row[0]) { snprintf(out, out_size, "%s", row[0]); ok = 1; }
  mysql_free_result(res);
  return ok;
}

// ========== 全部表元信息 ==========

char *db_dbmon_tables_json(void) {
  db_lock();
  cJSON *arr = cJSON_CreateArray();
  MYSQL_RES *res = q(
    "SELECT TABLE_NAME, AUTO_INCREMENT, UPDATE_TIME, DATA_LENGTH, INDEX_LENGTH, "
    "ENGINE, TABLE_ROWS, TABLE_COMMENT, CREATE_TIME "
    "FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() ORDER BY TABLE_NAME");
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "tableName", row[0] ? row[0] : "");
      // autoIncrement / updateTime 可空：缺失置 null（对齐 NestJS 原样返回 null）
      if (row[1]) cJSON_AddNumberToObject(o, "autoIncrement", (double)atoll(row[1]));
      else cJSON_AddNullToObject(o, "autoIncrement");
      if (row[2]) cJSON_AddStringToObject(o, "updateTime", row[2]);
      else cJSON_AddNullToObject(o, "updateTime");
      cJSON_AddNumberToObject(o, "dataLength", row[3] ? (double)atoll(row[3]) : 0);
      cJSON_AddNumberToObject(o, "indexLength", row[4] ? (double)atoll(row[4]) : 0);
      cJSON_AddStringToObject(o, "engine", row[5] ? row[5] : "");
      cJSON_AddNumberToObject(o, "tableRows", row[6] ? (double)atoll(row[6]) : 0);
      cJSON_AddStringToObject(o, "tableComment", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "createTime", row[8] ? row[8] : "");
      cJSON_AddItemToArray(arr, o);
    }
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

// ========== 表列信息 ==========

char *db_dbmon_columns_json(const char *table_name) {
  char safe[256];
  db_lock();
  if (!validate_table(table_name, safe, sizeof(safe))) { db_unlock(); return NULL; }
  char esc[256];
  db_escape(esc, safe);
  char sql[768];
  snprintf(sql, sizeof(sql),
    "SELECT COLUMN_NAME, COLUMN_TYPE, IS_NULLABLE, COLUMN_DEFAULT, COLUMN_COMMENT, "
    "COLUMN_KEY, EXTRA, ORDINAL_POSITION FROM information_schema.COLUMNS "
    "WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = '%s' ORDER BY ORDINAL_POSITION", esc);
  cJSON *arr = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "columnName", row[0] ? row[0] : "");
      cJSON_AddStringToObject(o, "columnType", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "isNullable", row[2] ? row[2] : "");
      if (row[3]) cJSON_AddStringToObject(o, "columnDefault", row[3]);
      else cJSON_AddNullToObject(o, "columnDefault");
      cJSON_AddStringToObject(o, "columnComment", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "columnKey", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "extra", row[6] ? row[6] : "");
      cJSON_AddNumberToObject(o, "ordinalPosition", row[7] ? (double)atoll(row[7]) : 0);
      cJSON_AddItemToArray(arr, o);
    }
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

// ========== 表索引 SHOW INDEX（列动态读取）==========

char *db_dbmon_indexes_json(const char *table_name) {
  char safe[256];
  db_lock();
  if (!validate_table(table_name, safe, sizeof(safe))) { db_unlock(); return NULL; }
  char sql[320];
  snprintf(sql, sizeof(sql), "SHOW INDEX FROM `%s`", safe);
  cJSON *arr = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    unsigned int nf = mysql_num_fields(res);
    MYSQL_FIELD *fields = mysql_fetch_fields(res);
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      for (unsigned int i = 0; i < nf; i++) {
        // Cardinality 对齐 NestJS/Go：以 string 返回；其余原样字符串（NULL→null）
        if (!row[i]) cJSON_AddNullToObject(o, fields[i].name);
        else cJSON_AddStringToObject(o, fields[i].name, row[i]);
      }
      cJSON_AddItemToArray(arr, o);
    }
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

// 取表主键列（复合主键，稳定排序兜底）。写入 out（最多 max），返回数量。调用方持锁
static int primary_key_columns(const char *table_name, char out[][64], int max) {
  char esc[256];
  db_escape(esc, table_name);
  char sql[640];
  snprintf(sql, sizeof(sql),
    "SELECT COLUMN_NAME FROM information_schema.KEY_COLUMN_USAGE "
    "WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = '%s' AND CONSTRAINT_NAME = 'PRIMARY' ORDER BY ORDINAL_POSITION", esc);
  MYSQL_RES *res = q(sql);
  int n = 0;
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && n < max) {
      if (row[0]) snprintf(out[n++], 64, "%s", row[0]);
    }
    mysql_free_result(res);
  }
  return n;
}

// ========== 表数据分页 ==========

char *db_dbmon_table_data_json(const char *table_name,
                               const char *filter_column, const char *filter_value, const char *filter_mode,
                               const char *order_by_column, const char *is_asc,
                               int page_num, int page_size) {
  char safe[256];
  db_lock();
  if (!validate_table(table_name, safe, sizeof(safe))) { db_unlock(); return NULL; }

  // WHERE（列名校验存在 + 值转义）
  char where[1024] = "";
  if (filter_column && filter_column[0] && filter_value && filter_value[0]) {
    char safe_col[256];
    if (!validate_column(safe, filter_column, safe_col, sizeof(safe_col))) { db_unlock(); return NULL; }
    char *ev = db_escape_dup(filter_value);
    if (!ev) { db_unlock(); return NULL; }
    if (filter_mode && strcmp(filter_mode, "exact") == 0)
      snprintf(where, sizeof(where), "WHERE `%s` = '%s'", safe_col, ev);
    else
      snprintf(where, sizeof(where), "WHERE `%s` LIKE '%%%s%%'", safe_col, ev);
    free(ev);
  }

  // ORDER BY（始终追加全部主键列兜底稳定排序，对齐 NestJS）
  char pk[16][64];
  int pk_n = primary_key_columns(safe, pk, 16);
  char order[1024] = "";
  if (order_by_column && order_by_column[0]) {
    char safe_oc[256];
    if (!validate_column(safe, order_by_column, safe_oc, sizeof(safe_oc))) { db_unlock(); return NULL; }
    const char *dir = (is_asc && strcmp(is_asc, "ascending") == 0) ? "ASC" : "DESC";
    int oo = snprintf(order, sizeof(order), "ORDER BY `%s` %s", safe_oc, dir);
    for (int i = 0; i < pk_n; i++) {
      if (strcmp(pk[i], safe_oc) != 0) {
        int _n = snprintf(order + oo, sizeof(order) - oo, ", `%s` %s", pk[i], dir);
        if (_n > 0) { oo += _n; if (oo >= (int)sizeof(order)) oo = (int)sizeof(order) - 1; }
      }
    }
  } else if (pk_n > 0) {
    int oo = snprintf(order, sizeof(order), "ORDER BY ");
    for (int i = 0; i < pk_n; i++) {
      int _n = snprintf(order + oo, sizeof(order) - oo, "%s`%s` ASC", i ? ", " : "", pk[i]);
      if (_n > 0) { oo += _n; if (oo >= (int)sizeof(order)) oo = (int)sizeof(order) - 1; }
    }
  }

  // COUNT
  long total = 0;
  char csql[1400];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM `%s` %s", safe, where);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  // 分页参数（对齐 server_go：默认 100，clamp 1..1000）
  int pn = page_num > 0 ? page_num : 1;
  int ps = (page_size > 0 && page_size <= DBMON_LIMIT) ? page_size : (page_size <= 0 ? 100 : DBMON_LIMIT);
  int skip = (pn - 1) * ps;

  // 数据 + 动态列
  char sql[2600];
  snprintf(sql, sizeof(sql), "SELECT * FROM `%s` %s %s LIMIT %d OFFSET %d", safe, where, order, ps, skip);
  cJSON *rows = cJSON_CreateArray();
  cJSON *columns = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    unsigned int nf = mysql_num_fields(res);
    MYSQL_FIELD *fields = mysql_fetch_fields(res);
    for (unsigned int i = 0; i < nf; i++)
      cJSON_AddItemToArray(columns, cJSON_CreateString(fields[i].name));
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      for (unsigned int i = 0; i < nf; i++) {
        if (!row[i]) cJSON_AddNullToObject(o, fields[i].name);
        else cJSON_AddStringToObject(o, fields[i].name, row[i]);
      }
      cJSON_AddItemToArray(rows, o);
    }
    mysql_free_result(res);
  } else {
    // 数据查询失败但表存在：列名从 information_schema 兜底（对齐 NestJS 空表分支）
    char esc[256];
    db_escape(esc, safe);
    char colsql[640];
    snprintf(colsql, sizeof(colsql),
      "SELECT COLUMN_NAME FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = '%s' ORDER BY ORDINAL_POSITION", esc);
    MYSQL_RES *colres = q(colsql);
    if (colres) {
      MYSQL_ROW r;
      while ((r = mysql_fetch_row(colres)) != NULL)
        if (r[0]) cJSON_AddItemToArray(columns, cJSON_CreateString(r[0]));
      mysql_free_result(colres);
    }
  }
  db_unlock();

  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "rows", rows);
  cJSON_AddNumberToObject(data, "total", (double)total);
  cJSON_AddItemToObject(data, "columns", columns);
  char *out = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  return out;
}

// ========== 建表语句 ==========

char *db_dbmon_create_sql_json(const char *table_name) {
  char safe[256];
  db_lock();
  if (!validate_table(table_name, safe, sizeof(safe))) { db_unlock(); return NULL; }
  char sql[320];
  snprintf(sql, sizeof(sql), "SHOW CREATE TABLE `%s`", safe);
  char *create_sql = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    // SHOW CREATE TABLE 返回 [Table, Create Table]，第二列是建表语句
    if (row && mysql_num_fields(res) >= 2 && row[1]) create_sql = strdup(row[1]);
    mysql_free_result(res);
  }
  db_unlock();

  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "tableName", safe);
  cJSON_AddStringToObject(data, "createSql", create_sql ? create_sql : "");
  if (create_sql) free(create_sql);
  char *out = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  return out;
}
