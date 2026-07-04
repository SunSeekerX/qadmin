// sms 模块 CRUD 查询实现（db_sms.h 声明的落地）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 列名/逻辑逐字对齐 NestJS sys_sms.service.ts。表无 tenant_id/del_flag → 硬删除、无租户过滤
// 敏感字段 api_key/api_secret 仅输出脱敏（对齐 @Sensitive），落库明文（全后端共库同口径）
#include "modules/system/db_sms.h"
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
    log_error("db_sms", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_sms", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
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

static void build_in(char *buf, int size, const long *ids, int count) {
  int off = snprintf(buf, size, "(");
  for (int i = 0; i < count; i++) off += snprintf(buf + off, size - off, "%s%ld", i ? "," : "", ids[i]);
  snprintf(buf + off, size - off, ")");
}

// ========== 渠道 ==========

char *db_sms_channel_list_json(const char *signature, const char *status, int page_num, int page_size) {
  char where[768];
  int woff = 0;
  db_lock();
  woff += snprintf(where + woff, sizeof(where) - woff, "1=1");
  if (signature && signature[0]) {
    char *esc = db_escape_dup(signature);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND signature LIKE '%%%s%%'", esc);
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
  char csql[900];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM sms_channel WHERE %s", where);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[1100];
  snprintf(sql, sizeof(sql),
    "SELECT id, signature, code, api_url, api_key, api_secret, status, remark, create_time, update_time "
    "FROM sms_channel WHERE %s ORDER BY create_time ASC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "signature", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "code", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "apiUrl", row[3] ? row[3] : "");
      // apiKey/apiSecret 输出脱敏（对齐 NestJS @Sensitive(password) → '******'），有值才打码
      cJSON_AddStringToObject(o, "apiKey", (row[4] && row[4][0]) ? "******" : "");
      cJSON_AddStringToObject(o, "apiSecret", (row[5] && row[5][0]) ? "******" : "");
      cJSON_AddStringToObject(o, "status", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "remark", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "createTime", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "updateTime", row[9] ? row[9] : "");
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

char *db_sms_channel_enabled_list_json(void) {
  db_lock();
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q("SELECT id, signature, code FROM sms_channel WHERE status='0' ORDER BY create_time ASC");
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "signature", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "code", row[2] ? row[2] : "");
      cJSON_AddItemToArray(rows, o);
    }
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(rows);
  cJSON_Delete(rows);
  return out;
}

char *db_sms_channel_one_json(long id) {
  char sql[512];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT id, signature, code, api_url, api_key, api_secret, status, remark, create_time, update_time "
    "FROM sms_channel WHERE id=%ld LIMIT 1", id);
  cJSON *o = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "signature", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "code", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "apiUrl", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "apiKey", (row[4] && row[4][0]) ? "******" : "");
      cJSON_AddStringToObject(o, "apiSecret", (row[5] && row[5][0]) ? "******" : "");
      cJSON_AddStringToObject(o, "status", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "remark", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "createTime", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "updateTime", row[9] ? row[9] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

db_result_t db_sms_channel_add_or_update(long id, const char *signature, const char *code, const char *api_url,
                                         const char *api_key, bool keep_key, const char *api_secret, bool keep_secret,
                                         const char *status, const char *remark, const char *cu_by) {
  db_result_t out = { 0 };
  db_lock();
  bool is_update = id > 0;

  if (is_update) {
    char chk[128];
    snprintf(chk, sizeof(chk), "SELECT id FROM sms_channel WHERE id=%ld LIMIT 1", id);
    MYSQL_RES *cr = q(chk);
    bool found = false;
    if (cr) { found = mysql_fetch_row(cr) != NULL; mysql_free_result(cr); }
    if (!found) { snprintf(out.err, sizeof(out.err), "渠道不存在"); db_unlock(); return out; }
  }

  char now[32];
  utc_now(now, sizeof(now));
  char *sig_e = db_escape_dup(signature ? signature : "");
  char *code_e = db_escape_dup(code ? code : "");
  char *url_e = db_escape_dup(api_url ? api_url : "");
  char *key_e = db_escape_dup(api_key ? api_key : "");
  char *secret_e = db_escape_dup(api_secret ? api_secret : "");
  char *status_e = db_escape_dup((status && status[0]) ? status : "0");
  char *remark_e = db_escape_dup(remark ? remark : "");
  char *by_e = db_escape_dup(cu_by ? cu_by : "");
  if (!sig_e || !code_e || !url_e || !key_e || !secret_e || !status_e || !remark_e || !by_e) {
    free(sig_e); free(code_e); free(url_e); free(key_e); free(secret_e); free(status_e); free(remark_e); free(by_e);
    snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }

  char sql[3072];
  if (is_update) {
    // 动态拼 SET：keep_key/keep_secret 时不更新对应密钥列，保留原值
    char set_key[400] = "", set_secret[800] = "";
    if (!keep_key) snprintf(set_key, sizeof(set_key), ", api_key='%s'", key_e);
    if (!keep_secret) snprintf(set_secret, sizeof(set_secret), ", api_secret='%s'", secret_e);
    snprintf(sql, sizeof(sql),
      "UPDATE sms_channel SET signature='%s', code='%s', api_url='%s'%s%s, status='%s', "
      "update_by='%s', update_time='%s' WHERE id=%ld",
      sig_e, code_e, url_e, set_key, set_secret, status_e, by_e, now, id);
    if (exec_sql(sql) < 0) {
      snprintf(out.err, sizeof(out.err), "更新失败");
      free(sig_e); free(code_e); free(url_e); free(key_e); free(secret_e); free(status_e); free(remark_e); free(by_e);
      db_unlock(); return out;
    }
    out.affected = id;
  } else {
    snprintf(sql, sizeof(sql),
      "INSERT INTO sms_channel (signature, code, api_url, api_key, api_secret, status, remark, "
      "create_by, update_by, create_time, update_time) "
      "VALUES ('%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s')",
      sig_e, code_e, url_e, key_e, secret_e, status_e, remark_e, by_e, by_e, now, now);
    if (exec_sql(sql) < 0) {
      snprintf(out.err, sizeof(out.err), "新增失败");
      free(sig_e); free(code_e); free(url_e); free(key_e); free(secret_e); free(status_e); free(remark_e); free(by_e);
      db_unlock(); return out;
    }
    out.affected = (long)mysql_insert_id(db_conn());
  }
  free(sig_e); free(code_e); free(url_e); free(key_e); free(secret_e); free(status_e); free(remark_e); free(by_e);
  db_unlock();
  out.ok = true;
  return out;
}

db_result_t db_sms_channel_delete(const long *ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  build_in(in, sizeof(in), ids, count);
  char sql[4300];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM sms_channel WHERE id IN %s", in);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

// ========== 模板 ==========

char *db_sms_template_list_json(const char *code, const char *status, int page_num, int page_size) {
  char where[768];
  int woff = 0;
  db_lock();
  woff += snprintf(where + woff, sizeof(where) - woff, "1=1");
  if (code && code[0]) {
    char *esc = db_escape_dup(code);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND code LIKE '%%%s%%'", esc);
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
  char csql[900];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM sms_template WHERE %s", where);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[1100];
  snprintf(sql, sizeof(sql),
    "SELECT id, code, name, content, api_template_id, channel_id, status, remark, create_time, update_time "
    "FROM sms_template WHERE %s ORDER BY create_time ASC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "code", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "name", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "content", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "apiTemplateId", row[4] ? row[4] : "");
      cJSON_AddNumberToObject(o, "channelId", row[5] ? (double)atol(row[5]) : 0);
      cJSON_AddStringToObject(o, "status", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "remark", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "createTime", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "updateTime", row[9] ? row[9] : "");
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

char *db_sms_template_one_json(long id) {
  char sql[512];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT id, code, name, content, api_template_id, channel_id, status, remark, create_time, update_time "
    "FROM sms_template WHERE id=%ld LIMIT 1", id);
  cJSON *o = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "code", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "name", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "content", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "apiTemplateId", row[4] ? row[4] : "");
      cJSON_AddNumberToObject(o, "channelId", row[5] ? (double)atol(row[5]) : 0);
      cJSON_AddStringToObject(o, "status", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "remark", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "createTime", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "updateTime", row[9] ? row[9] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

bool db_sms_template_code_exists(const char *code, long exclude_id) {
  if (!code || !code[0]) return false;
  char sql[512];
  db_lock();
  char *esc = db_escape_dup(code);
  if (!esc) { db_unlock(); return false; }
  if (exclude_id > 0)
    snprintf(sql, sizeof(sql), "SELECT id FROM sms_template WHERE code='%s' AND id<>%ld LIMIT 1", esc, exclude_id);
  else
    snprintf(sql, sizeof(sql), "SELECT id FROM sms_template WHERE code='%s' LIMIT 1", esc);
  free(esc);
  bool exists = false;
  MYSQL_RES *res = q(sql);
  if (res) { exists = mysql_fetch_row(res) != NULL; mysql_free_result(res); }
  db_unlock();
  return exists;
}

db_result_t db_sms_template_add_or_update(long id, const char *code, const char *name, const char *content,
                                          const char *api_template_id, long channel_id, const char *status,
                                          const char *remark, const char *cu_by) {
  db_result_t out = { 0 };
  db_lock();
  bool is_update = id > 0;

  if (is_update) {
    char chk[128];
    snprintf(chk, sizeof(chk), "SELECT id FROM sms_template WHERE id=%ld LIMIT 1", id);
    MYSQL_RES *cr = q(chk);
    bool found = false;
    if (cr) { found = mysql_fetch_row(cr) != NULL; mysql_free_result(cr); }
    if (!found) { snprintf(out.err, sizeof(out.err), "模板不存在"); db_unlock(); return out; }
  }

  char now[32];
  utc_now(now, sizeof(now));
  char *code_e = db_escape_dup(code ? code : "");
  char *name_e = db_escape_dup(name ? name : "");
  char *api_e = db_escape_dup(api_template_id ? api_template_id : "");
  char *status_e = db_escape_dup((status && status[0]) ? status : "0");
  char *remark_e = db_escape_dup(remark ? remark : "");
  char *by_e = db_escape_dup(cu_by ? cu_by : "");
  if (!code_e || !name_e || !api_e || !status_e || !remark_e || !by_e) {
    free(code_e); free(name_e); free(api_e); free(status_e); free(remark_e); free(by_e);
    snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }

  const char *content_in = content ? content : "";
  size_t clen = strlen(content_in);
  char *content_e = malloc(clen * 2 + 1);
  if (!content_e) {
    free(code_e); free(name_e); free(api_e); free(status_e); free(remark_e); free(by_e);
    snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }
  db_escape(content_e, content_in);

  size_t sqlsize = clen * 2 + 2048;
  char *sql = malloc(sqlsize);
  if (!sql) {
    free(content_e);
    free(code_e); free(name_e); free(api_e); free(status_e); free(remark_e); free(by_e);
    snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }

  if (is_update) {
    snprintf(sql, sqlsize,
      "UPDATE sms_template SET code='%s', name='%s', content='%s', api_template_id='%s', "
      "channel_id=%ld, status='%s', update_by='%s', update_time='%s' WHERE id=%ld",
      code_e, name_e, content_e, api_e, channel_id, status_e, by_e, now, id);
    if (exec_sql(sql) < 0) {
      snprintf(out.err, sizeof(out.err), "更新失败");
      free(content_e); free(sql);
      free(code_e); free(name_e); free(api_e); free(status_e); free(remark_e); free(by_e);
      db_unlock(); return out;
    }
    out.affected = id;
  } else {
    snprintf(sql, sqlsize,
      "INSERT INTO sms_template (code, name, content, api_template_id, channel_id, status, remark, "
      "create_by, update_by, create_time, update_time) "
      "VALUES ('%s', '%s', '%s', '%s', %ld, '%s', '%s', '%s', '%s', '%s', '%s')",
      code_e, name_e, content_e, api_e, channel_id, status_e, remark_e, by_e, by_e, now, now);
    if (exec_sql(sql) < 0) {
      snprintf(out.err, sizeof(out.err), "新增失败");
      free(content_e); free(sql);
      free(code_e); free(name_e); free(api_e); free(status_e); free(remark_e); free(by_e);
      db_unlock(); return out;
    }
    out.affected = (long)mysql_insert_id(db_conn());
  }
  free(content_e);
  free(sql);
  free(code_e); free(name_e); free(api_e); free(status_e); free(remark_e); free(by_e);
  db_unlock();
  out.ok = true;
  return out;
}

db_result_t db_sms_template_delete(const long *ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  build_in(in, sizeof(in), ids, count);
  char sql[4300];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM sms_template WHERE id IN %s", in);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

// ========== 日志 / 发送 ==========

char *db_sms_log_list_json(const char *mobile, const char *send_status, int page_num, int page_size) {
  char where[768];
  int woff = 0;
  db_lock();
  woff += snprintf(where + woff, sizeof(where) - woff, "1=1");
  if (mobile && mobile[0]) {
    char *esc = db_escape_dup(mobile);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND mobile LIKE '%%%s%%'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (send_status && send_status[0]) {
    char *esc = db_escape_dup(send_status);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND send_status='%s'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }

  long total = 0;
  char csql[900];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM sms_log WHERE %s", where);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[1100];
  snprintf(sql, sizeof(sql),
    "SELECT id, channel_id, template_id, template_code, mobile, content, params, send_status, error_msg, create_time "
    "FROM sms_log WHERE %s ORDER BY id DESC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddNumberToObject(o, "channelId", row[1] ? (double)atol(row[1]) : 0);
      cJSON_AddNumberToObject(o, "templateId", row[2] ? (double)atol(row[2]) : 0);
      cJSON_AddStringToObject(o, "templateCode", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "mobile", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "content", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "params", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "sendStatus", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "errorMsg", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "createTime", row[9] ? row[9] : "");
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

sms_template_row_t db_sms_template_by_code(const char *code) {
  sms_template_row_t out = { 0 };
  if (!code || !code[0]) return out;
  char sql[512];
  db_lock();
  char *esc = db_escape_dup(code);
  if (!esc) { db_unlock(); return out; }
  snprintf(sql, sizeof(sql),
    "SELECT id, channel_id, api_template_id, content FROM sms_template WHERE code='%s' AND status='0' LIMIT 1", esc);
  free(esc);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      out.found = true;
      out.id = row[0] ? atol(row[0]) : 0;
      out.channel_id = row[1] ? atol(row[1]) : 0;
      if (row[2]) strncpy(out.api_template_id, row[2], sizeof(out.api_template_id) - 1);
      out.content = strdup(row[3] ? row[3] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  return out;
}

sms_channel_row_t db_sms_channel_by_id(long id) {
  sms_channel_row_t out = { 0 };
  char sql[256];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT id, signature, code, api_url, api_key, api_secret FROM sms_channel WHERE id=%ld AND status='0' LIMIT 1", id);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      out.found = true;
      out.id = row[0] ? atol(row[0]) : 0;
      if (row[1]) strncpy(out.signature, row[1], sizeof(out.signature) - 1);
      if (row[2]) strncpy(out.code, row[2], sizeof(out.code) - 1);
      if (row[3]) strncpy(out.api_url, row[3], sizeof(out.api_url) - 1);
      if (row[4]) strncpy(out.api_key, row[4], sizeof(out.api_key) - 1);
      if (row[5]) strncpy(out.api_secret, row[5], sizeof(out.api_secret) - 1);
    }
    mysql_free_result(res);
  }
  db_unlock();
  return out;
}

long db_sms_log_insert(long channel_id, long template_id, const char *template_code, const char *mobile,
                       const char *content, const char *params, const char *send_status, const char *error_msg) {
  char now[32];
  utc_now(now, sizeof(now));
  char status_e[8], err_e[1100];
  db_lock();
  char *code_e = db_escape_dup(template_code ? template_code : "");
  char *mobile_e = db_escape_dup(mobile ? mobile : "");
  if (!code_e || !mobile_e) { free(code_e); free(mobile_e); db_unlock(); return -1; }
  db_escape(status_e, (send_status && send_status[0]) ? send_status : "2");
  char err_trunc[513];
  snprintf(err_trunc, sizeof(err_trunc), "%s", error_msg ? error_msg : "");
  db_escape(err_e, err_trunc);

  const char *content_in = content ? content : "";
  const char *params_in = params ? params : "";
  size_t clen = strlen(content_in), plen = strlen(params_in);
  char *content_e = malloc(clen * 2 + 1);
  char *params_e = malloc(plen * 2 + 1);
  if (!content_e || !params_e) { free(content_e); free(params_e); free(code_e); free(mobile_e); db_unlock(); return -1; }
  db_escape(content_e, content_in);
  db_escape(params_e, params_in);

  size_t sqlsize = clen * 2 + plen * 2 + 2048;
  char *sql = malloc(sqlsize);
  if (!sql) { free(content_e); free(params_e); free(code_e); free(mobile_e); db_unlock(); return -1; }
  // params 为空串时写 NULL（对齐 NestJS log.params = params ? JSON.stringify : null）
  if (params_in[0])
    snprintf(sql, sqlsize,
      "INSERT INTO sms_log (channel_id, template_id, template_code, mobile, content, params, send_status, error_msg, create_time) "
      "VALUES (%ld, %ld, '%s', '%s', '%s', '%s', '%s', '%s', '%s')",
      channel_id, template_id, code_e, mobile_e, content_e, params_e, status_e, err_e, now);
  else
    snprintf(sql, sqlsize,
      "INSERT INTO sms_log (channel_id, template_id, template_code, mobile, content, params, send_status, error_msg, create_time) "
      "VALUES (%ld, %ld, '%s', '%s', '%s', NULL, '%s', '%s', '%s')",
      channel_id, template_id, code_e, mobile_e, content_e, status_e, err_e, now);
  long ins = -1;
  if (exec_sql(sql) >= 0) ins = (long)mysql_insert_id(db_conn());
  free(content_e);
  free(params_e);
  free(code_e);
  free(mobile_e);
  free(sql);
  db_unlock();
  return ins;
}
