// sys_dict_type / sys_dict_data CRUD 查询实现（db_config.h 中 dict 段声明的落地）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 列名/逻辑逐字对齐 NestJS sys_dict.service.ts；dict 无软删（硬删），无租户列
// 字典数据按 dict_type_dict_id 关联 sys_dict_type（程序关联，无外键）
#include "modules/system/db_config.h"
#include "common/db_internal.h"
#include "common/log.h"

#include <mysql/mysql.h>
#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static MYSQL_RES *q(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_dict", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_dict", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
    return -1;
  }
  return (int)mysql_affected_rows(c);
}

static void utc_now(char *out, int size) {
  time_t t = time(NULL);
  struct tm tmv;
  gmtime_r(&t, &tmv);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tmv);
}

// 可空字符串列：空串→NULL，否则 'escaped'
static void sql_str_or_null(char *out, int size, const char *v) {
  if (!v || !v[0]) {
    snprintf(out, size, "NULL");
    return;
  }
  char *esc = db_escape_dup(v);
  if (!esc) {
    snprintf(out, size, "NULL");
    return;
  }
  snprintf(out, size, "'%s'", esc);
  free(esc);
}

// ========== 字典类型 列表 ==========

char *db_dict_type_list_json(const char *dict_name, const char *dict_type, const char *status,
                             const char *begin_utc, const char *end_utc, int page_num, int page_size) {
  db_lock();
  char *esc_name = NULL, *esc_type = NULL, *esc_status = NULL, *esc_begin = NULL, *esc_end = NULL;
  if (dict_name && dict_name[0]) esc_name = db_escape_dup(dict_name);
  if (dict_type && dict_type[0]) esc_type = db_escape_dup(dict_type);
  if (status && status[0]) esc_status = db_escape_dup(status);
  if (begin_utc && begin_utc[0]) esc_begin = db_escape_dup(begin_utc);
  if (end_utc && end_utc[0]) esc_end = db_escape_dup(end_utc);

  char where[1280];
  int wo = snprintf(where, sizeof(where), " WHERE 1=1");
  if (esc_name) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND dict_name LIKE '%%%s%%'", esc_name); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (esc_type) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND dict_type LIKE '%%%s%%'", esc_type); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (esc_status) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND status = '%s'", esc_status); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (esc_begin) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND create_time >= '%s'", esc_begin); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (esc_end) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND create_time <= '%s'", esc_end); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  free(esc_name); free(esc_type); free(esc_status); free(esc_begin); free(esc_end);

  char sql[2048];
  long total = 0;
  snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM sys_dict_type%s", where);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0]) total = atol(row[0]);
    mysql_free_result(res);
  }

  int so = snprintf(sql, sizeof(sql),
    "SELECT dict_id, dict_name, dict_type, status, create_time, update_time, create_by, update_by, remark "
    "FROM sys_dict_type%s ORDER BY create_time ASC", where);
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
      cJSON_AddNumberToObject(o, "dictId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "dictName", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "dictType", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "status", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "createTime", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "updateTime", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "createBy", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "updateBy", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "remark", row[8] ? row[8] : "");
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

char *db_dict_type_all_json(void) {
  cJSON *arr = cJSON_CreateArray();
  db_lock();
  MYSQL_RES *res = q(
    "SELECT dict_id, dict_name, dict_type, status, create_time, remark "
    "FROM sys_dict_type ORDER BY create_time ASC");
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "dictId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "dictName", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "dictType", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "status", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "createTime", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "remark", row[5] ? row[5] : "");
      cJSON_AddItemToArray(arr, o);
    }
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

char *db_dict_type_one_json(long dict_id) {
  char sql[256];
  snprintf(sql, sizeof(sql),
    "SELECT dict_id, dict_name, dict_type, status, create_time, update_time, create_by, update_by, remark "
    "FROM sys_dict_type WHERE dict_id=%ld", dict_id);
  db_lock();
  MYSQL_RES *res = q(sql);
  cJSON *o = NULL;
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "dictId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "dictName", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "dictType", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "status", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "createTime", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "updateTime", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "createBy", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "updateBy", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "remark", row[8] ? row[8] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

bool db_dict_type_exists(const char *dict_type, long exclude_id) {
  if (!dict_type || !dict_type[0]) return false;
  db_lock();
  char *esc = db_escape_dup(dict_type);
  if (!esc) { db_unlock(); return false; }
  char sql[512];
  int off = snprintf(sql, sizeof(sql), "SELECT 1 FROM sys_dict_type WHERE dict_type='%s'", esc);
  free(esc);
  if (off >= (int)sizeof(sql)) off = (int)sizeof(sql) - 1;
  if (exclude_id > 0) { int _n = snprintf(sql + off, sizeof(sql) - off, " AND dict_id != %ld", exclude_id); if (_n > 0) { off += _n; if (off >= (int)sizeof(sql)) off = (int)sizeof(sql) - 1; } }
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

db_result_t db_dict_type_add_or_update(long dict_id, const char *dict_name, const char *dict_type,
                                       const char *status, const char *remark, const char *cu_by,
                                       bool is_update) {
  db_result_t out = { 0 };
  db_lock();
  char now[32];
  utc_now(now, sizeof(now));
  char *name_esc = db_escape_dup(dict_name ? dict_name : "");
  char *type_esc = db_escape_dup(dict_type ? dict_type : "");
  char *remark_esc = db_escape_dup(remark ? remark : "");
  char *by_esc = db_escape_dup(cu_by ? cu_by : "");
  char *status_esc = db_escape_dup((status && status[0]) ? status : "0");
  if (!name_esc || !type_esc || !remark_esc || !by_esc || !status_esc) {
    free(name_esc); free(type_esc); free(remark_esc); free(by_esc); free(status_esc);
    snprintf(out.err, sizeof(out.err), is_update ? "更新失败" : "新增失败");
    db_unlock();
    return out;
  }

  char sql[1280];
  if (is_update) {
    snprintf(sql, sizeof(sql),
      "UPDATE sys_dict_type SET dict_name='%s', dict_type='%s', status='%s', remark='%s', "
      "update_by='%s', update_time='%s' WHERE dict_id=%ld",
      name_esc, type_esc, status_esc, remark_esc, by_esc, now, dict_id);
    if (exec_sql(sql) < 0) {
      free(name_esc); free(type_esc); free(remark_esc); free(by_esc); free(status_esc);
      snprintf(out.err, sizeof(out.err), "更新失败");
      db_unlock();
      return out;
    }
    out.affected = dict_id;
  } else {
    snprintf(sql, sizeof(sql),
      "INSERT INTO sys_dict_type (dict_name, dict_type, status, remark, create_by, update_by, "
      "create_time, update_time) VALUES ('%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s')",
      name_esc, type_esc, status_esc, remark_esc, by_esc, by_esc, now, now);
    if (exec_sql(sql) < 0) {
      free(name_esc); free(type_esc); free(remark_esc); free(by_esc); free(status_esc);
      snprintf(out.err, sizeof(out.err), "新增失败");
      db_unlock();
      return out;
    }
    out.affected = (long)mysql_insert_id(db_conn());
  }
  free(name_esc); free(type_esc); free(remark_esc); free(by_esc); free(status_esc);
  db_unlock();
  out.ok = true;
  return out;
}

db_result_t db_dict_type_delete(const long *ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  db_lock();
  char in_list[2048];
  int io = 0;
  for (int i = 0; i < count; i++) {
    int _n = snprintf(in_list + io, sizeof(in_list) - io, "%s%ld", i ? "," : "", ids[i]);
    if (_n > 0) { io += _n; if (io >= (int)sizeof(in_list)) { io = (int)sizeof(in_list) - 1; break; } }
  }
  // 对齐 service：任一类型下存在字典数据则整体拒绝（先列出有数据的 dict_id）
  char sql[2560];
  snprintf(sql, sizeof(sql),
    "SELECT dt.dict_id FROM sys_dict_type dt WHERE dt.dict_id IN (%s) AND EXISTS "
    "(SELECT 1 FROM sys_dict_data dd WHERE dd.dict_type_dict_id = dt.dict_id)", in_list);
  char bad_ids[512] = "";
  int bo = 0;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      int _n = snprintf(bad_ids + bo, sizeof(bad_ids) - bo, "%s%s", bo ? "、" : "", row[0] ? row[0] : "");
      if (_n > 0) { bo += _n; if (bo >= (int)sizeof(bad_ids)) { bo = (int)sizeof(bad_ids) - 1; break; } }
    }
    mysql_free_result(res);
  }
  if (bad_ids[0]) {
    snprintf(out.err, sizeof(out.err), "字典编号为%s的字典存在字典值，请先删除字典值", bad_ids);
    db_unlock();
    return out;
  }
  snprintf(sql, sizeof(sql), "DELETE FROM sys_dict_type WHERE dict_id IN (%s)", in_list);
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

// ========== 字典数据 ==========

char *db_dict_data_list_json(const char *dict_type, const char *dict_label, const char *status,
                             int page_num, int page_size) {
  db_lock();
  char *esc_type = NULL, *esc_label = NULL, *esc_status = NULL;
  if (dict_type && dict_type[0]) esc_type = db_escape_dup(dict_type);
  if (dict_label && dict_label[0]) esc_label = db_escape_dup(dict_label);
  if (status && status[0]) esc_status = db_escape_dup(status);

  // 关联 sys_dict_type 取 dictType（对齐 service innerJoin dict_type=:dictType）
  char from_where[1536];
  int fo = snprintf(from_where, sizeof(from_where),
    " FROM sys_dict_data dd INNER JOIN sys_dict_type dt "
    "ON dt.dict_id = dd.dict_type_dict_id AND dt.dict_type='%s' WHERE 1=1", esc_type ? esc_type : "");
  if (fo >= (int)sizeof(from_where)) fo = (int)sizeof(from_where) - 1;
  if (esc_label) { int _n = snprintf(from_where + fo, sizeof(from_where) - fo, " AND dd.dict_label LIKE '%%%s%%'", esc_label); if (_n > 0) { fo += _n; if (fo >= (int)sizeof(from_where)) fo = (int)sizeof(from_where) - 1; } }
  if (esc_status) { int _n = snprintf(from_where + fo, sizeof(from_where) - fo, " AND dd.status = '%s'", esc_status); if (_n > 0) { fo += _n; if (fo >= (int)sizeof(from_where)) fo = (int)sizeof(from_where) - 1; } }
  free(esc_type); free(esc_label); free(esc_status);

  char sql[2560];
  long total = 0;
  snprintf(sql, sizeof(sql), "SELECT COUNT(*)%s", from_where);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0]) total = atol(row[0]);
    mysql_free_result(res);
  }

  int so = snprintf(sql, sizeof(sql),
    "SELECT dd.dict_data, dd.dict_sort, dd.dict_label, dd.dict_value, dd.css_class, dd.list_class, "
    "dd.is_default, dd.status, dd.dict_type_dict_id, dd.create_time, dd.update_time, dd.create_by, "
    "dd.update_by, dd.remark%s ORDER BY dd.dict_sort ASC, dd.create_time ASC", from_where);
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
      cJSON_AddNumberToObject(o, "dictCode", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddNumberToObject(o, "dictSort", row[1] ? (double)atol(row[1]) : 0);
      cJSON_AddStringToObject(o, "dictLabel", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "dictValue", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "cssClass", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "listClass", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "isDefault", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "status", row[7] ? row[7] : "");
      if (row[8]) cJSON_AddNumberToObject(o, "dictTypeId", (double)atol(row[8]));
      cJSON_AddStringToObject(o, "createTime", row[9] ? row[9] : "");
      cJSON_AddStringToObject(o, "updateTime", row[10] ? row[10] : "");
      cJSON_AddStringToObject(o, "createBy", row[11] ? row[11] : "");
      cJSON_AddStringToObject(o, "updateBy", row[12] ? row[12] : "");
      cJSON_AddStringToObject(o, "remark", row[13] ? row[13] : "");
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

char *db_dict_data_by_type_json(const char *dict_type) {
  cJSON *arr = cJSON_CreateArray();
  db_lock();
  char *esc_type = NULL;
  if (dict_type && dict_type[0]) esc_type = db_escape_dup(dict_type);
  // 对齐 getDictDataByDictType：type.status=0 且 data.status=0，按 dict_sort 排序
  char sql[1024];
  snprintf(sql, sizeof(sql),
    "SELECT dd.dict_data, dd.dict_sort, dd.dict_label, dd.dict_value, dd.css_class, dd.list_class, "
    "dd.is_default, dd.status, dd.dict_type_dict_id, dd.create_by, dd.remark "
    "FROM sys_dict_data dd INNER JOIN sys_dict_type dt "
    "ON dt.dict_id = dd.dict_type_dict_id AND dt.status='0' AND dt.dict_type='%s' "
    "WHERE dd.status='0' ORDER BY dd.dict_sort ASC", esc_type ? esc_type : "");
  free(esc_type);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "dictCode", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddNumberToObject(o, "dictSort", row[1] ? (double)atol(row[1]) : 0);
      cJSON_AddStringToObject(o, "dictLabel", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "dictValue", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "cssClass", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "listClass", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "isDefault", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "status", row[7] ? row[7] : "");
      if (row[8]) cJSON_AddNumberToObject(o, "dictTypeId", (double)atol(row[8]));
      cJSON_AddStringToObject(o, "createBy", row[9] ? row[9] : "");
      cJSON_AddStringToObject(o, "remark", row[10] ? row[10] : "");
      cJSON_AddItemToArray(arr, o);
    }
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

char *db_dict_data_one_json(long dict_code) {
  char sql[640];
  snprintf(sql, sizeof(sql),
    "SELECT dd.dict_data, dd.dict_sort, dd.dict_label, dd.dict_value, dd.css_class, dd.list_class, "
    "dd.is_default, dd.status, dd.dict_type_dict_id, dt.dict_type, dd.create_time, dd.create_by, dd.remark "
    "FROM sys_dict_data dd INNER JOIN sys_dict_type dt ON dt.dict_id = dd.dict_type_dict_id "
    "WHERE dd.dict_data=%ld", dict_code);
  db_lock();
  MYSQL_RES *res = q(sql);
  cJSON *o = NULL;
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "dictCode", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddNumberToObject(o, "dictSort", row[1] ? (double)atol(row[1]) : 0);
      cJSON_AddStringToObject(o, "dictLabel", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "dictValue", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "cssClass", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "listClass", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "isDefault", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "status", row[7] ? row[7] : "");
      if (row[8]) cJSON_AddNumberToObject(o, "dictTypeId", (double)atol(row[8]));
      cJSON_AddStringToObject(o, "dictType", row[9] ? row[9] : "");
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

bool db_dict_data_value_exists(const char *dict_type, const char *dict_value, long exclude_code) {
  if (!dict_type || !dict_type[0]) return false;
  db_lock();
  char *esc_type = db_escape_dup(dict_type);
  char *esc_value = (dict_value && dict_value[0]) ? db_escape_dup(dict_value) : strdup("");
  if (!esc_type || !esc_value) { free(esc_type); free(esc_value); db_unlock(); return false; }
  char sql[768];
  int off = snprintf(sql, sizeof(sql),
    "SELECT 1 FROM sys_dict_data dd INNER JOIN sys_dict_type dt "
    "ON dt.dict_id = dd.dict_type_dict_id AND dt.dict_type='%s' WHERE dd.dict_value='%s'",
    esc_type, esc_value);
  free(esc_type); free(esc_value);
  if (off >= (int)sizeof(sql)) off = (int)sizeof(sql) - 1;
  if (exclude_code > 0) { int _n = snprintf(sql + off, sizeof(sql) - off, " AND dd.dict_data != %ld", exclude_code); if (_n > 0) { off += _n; if (off >= (int)sizeof(sql)) off = (int)sizeof(sql) - 1; } }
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

bool db_dict_type_name_exists(const char *dict_type) {
  return db_dict_type_exists(dict_type, 0);
}

db_result_t db_dict_data_add_or_update(long dict_code, const char *dict_type, long dict_sort,
                                       const char *dict_label, const char *dict_value,
                                       const char *css_class, const char *list_class,
                                       const char *is_default, const char *status,
                                       const char *remark, const char *cu_by, bool is_update) {
  db_result_t out = { 0 };
  db_lock();

  // 解析 dict_type → dict_type_dict_id（对齐 service findByDictType）
  char *esc_type = db_escape_dup(dict_type ? dict_type : "");
  if (!esc_type) {
    snprintf(out.err, sizeof(out.err), "字典类型不存在");
    db_unlock();
    return out;
  }
  char tsql[512];
  snprintf(tsql, sizeof(tsql), "SELECT dict_id FROM sys_dict_type WHERE dict_type='%s' LIMIT 1", esc_type);
  free(esc_type);
  long type_id = 0;
  MYSQL_RES *tres = q(tsql);
  if (tres) {
    MYSQL_ROW trow = mysql_fetch_row(tres);
    if (trow && trow[0]) type_id = atol(trow[0]);
    mysql_free_result(tres);
  }
  if (type_id <= 0) {
    snprintf(out.err, sizeof(out.err), "字典类型不存在");
    db_unlock();
    return out;
  }

  char now[32];
  utc_now(now, sizeof(now));
  // is_default/status 来自 body 无长度校验(server_c 不做 DTO 校验)，须堆转义防定长栈溢出
  char *default_esc = db_escape_dup((is_default && is_default[0]) ? is_default : "N");
  char *status_esc = db_escape_dup((status && status[0]) ? status : "0");
  char *label_esc = db_escape_dup(dict_label ? dict_label : "");
  char *value_esc = db_escape_dup(dict_value ? dict_value : "");
  char *remark_esc = db_escape_dup(remark ? remark : "");
  char *by_esc = db_escape_dup(cu_by ? cu_by : "");
  if (!default_esc || !status_esc || !label_esc || !value_esc || !remark_esc || !by_esc) {
    free(default_esc); free(status_esc); free(label_esc); free(value_esc); free(remark_esc); free(by_esc);
    snprintf(out.err, sizeof(out.err), is_update ? "更新失败" : "新增失败");
    db_unlock();
    return out;
  }
  char css_v[256], list_v[256];
  sql_str_or_null(css_v, sizeof(css_v), css_class);
  sql_str_or_null(list_v, sizeof(list_v), list_class);

  char sql[2048];
  if (is_update) {
    snprintf(sql, sizeof(sql),
      "UPDATE sys_dict_data SET dict_sort=%ld, dict_label='%s', dict_value='%s', css_class=%s, "
      "list_class=%s, is_default='%s', status='%s', dict_type_dict_id=%ld, remark='%s', "
      "update_by='%s', update_time='%s' WHERE dict_data=%ld",
      dict_sort, label_esc, value_esc, css_v, list_v, default_esc, status_esc, type_id,
      remark_esc, by_esc, now, dict_code);
    if (exec_sql(sql) < 0) {
      free(default_esc); free(status_esc); free(label_esc); free(value_esc); free(remark_esc); free(by_esc);
      snprintf(out.err, sizeof(out.err), "更新失败");
      db_unlock();
      return out;
    }
    out.affected = dict_code;
  } else {
    snprintf(sql, sizeof(sql),
      "INSERT INTO sys_dict_data (dict_sort, dict_label, dict_value, css_class, list_class, "
      "is_default, status, dict_type_dict_id, remark, create_by, update_by, create_time, update_time) "
      "VALUES (%ld, '%s', '%s', %s, %s, '%s', '%s', %ld, '%s', '%s', '%s', '%s', '%s')",
      dict_sort, label_esc, value_esc, css_v, list_v, default_esc, status_esc, type_id,
      remark_esc, by_esc, by_esc, now, now);
    if (exec_sql(sql) < 0) {
      free(default_esc); free(status_esc); free(label_esc); free(value_esc); free(remark_esc); free(by_esc);
      snprintf(out.err, sizeof(out.err), "新增失败");
      db_unlock();
      return out;
    }
    out.affected = (long)mysql_insert_id(db_conn());
  }
  free(default_esc); free(status_esc); free(label_esc); free(value_esc); free(remark_esc); free(by_esc);
  db_unlock();
  out.ok = true;
  return out;
}

db_result_t db_dict_data_delete(const long *codes, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  db_lock();
  char in_list[2048];
  int io = 0;
  for (int i = 0; i < count; i++) {
    int _n = snprintf(in_list + io, sizeof(in_list) - io, "%s%ld", i ? "," : "", codes[i]);
    if (_n > 0) { io += _n; if (io >= (int)sizeof(in_list)) { io = (int)sizeof(in_list) - 1; break; } }
  }
  char sql[2304];
  snprintf(sql, sizeof(sql), "DELETE FROM sys_dict_data WHERE dict_data IN (%s)", in_list);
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
