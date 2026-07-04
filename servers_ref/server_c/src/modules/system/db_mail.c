// mail 模块 CRUD 查询实现（db_mail.h 声明的落地）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 列名/逻辑逐字对齐 NestJS sys_mail.service.ts。表无 tenant_id/del_flag → 硬删除、无租户过滤
// 敏感字段 password 仅输出脱敏（对齐 @Sensitive），落库明文（全后端共库，NestJS/Go/Rust 同此口径）
#include "modules/system/db_mail.h"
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
    log_error("db_mail", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，返回受影响行数；失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_mail", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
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

// 拼 IN(...) 列表到 buf
static void build_in(char *buf, int size, const long *ids, int count) {
  int off = snprintf(buf, size, "(");
  for (int i = 0; i < count; i++) off += snprintf(buf + off, size - off, "%s%ld", i ? "," : "", ids[i]);
  snprintf(buf + off, size - off, ")");
}

// ========== 账号 ==========

char *db_mail_account_list_json(const char *mail, const char *status, int page_num, int page_size) {
  char where[768];
  int woff = 0;
  db_lock();
  woff += snprintf(where + woff, sizeof(where) - woff, "1=1");
  if (mail && mail[0]) {
    char *esc = db_escape_dup(mail);
    if (esc) {
      int n = snprintf(where + woff, sizeof(where) - woff, " AND mail LIKE '%%%s%%'", esc);
      if (n > 0) { woff += n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (status && status[0]) {
    char *esc = db_escape_dup(status);
    if (esc) {
      int n = snprintf(where + woff, sizeof(where) - woff, " AND status='%s'", esc);
      if (n > 0) { woff += n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }

  long total = 0;
  char csql[900];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM mail_account WHERE %s", where);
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
    "SELECT id, name, mail, username, password, host, port, `ssl`, status, remark, create_time, update_time "
    "FROM mail_account WHERE %s ORDER BY create_time ASC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "mail", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "username", row[3] ? row[3] : "");
      // password 输出脱敏（对齐 NestJS @Sensitive(password) → '******'），有值才打码
      cJSON_AddStringToObject(o, "password", (row[4] && row[4][0]) ? "******" : "");
      cJSON_AddStringToObject(o, "host", row[5] ? row[5] : "");
      cJSON_AddNumberToObject(o, "port", row[6] ? (double)atol(row[6]) : 0);
      cJSON_AddStringToObject(o, "ssl", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "status", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "remark", row[9] ? row[9] : "");
      cJSON_AddStringToObject(o, "createTime", row[10] ? row[10] : "");
      cJSON_AddStringToObject(o, "updateTime", row[11] ? row[11] : "");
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

char *db_mail_account_enabled_list_json(void) {
  db_lock();
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q("SELECT id, name, mail FROM mail_account WHERE status='0' ORDER BY create_time ASC");
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "mail", row[2] ? row[2] : "");
      cJSON_AddItemToArray(rows, o);
    }
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(rows);
  cJSON_Delete(rows);
  return out;
}

char *db_mail_account_one_json(long id) {
  char sql[512];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT id, name, mail, username, password, host, port, `ssl`, status, remark, create_time, update_time "
    "FROM mail_account WHERE id=%ld LIMIT 1", id);
  cJSON *o = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "mail", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "username", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "password", (row[4] && row[4][0]) ? "******" : "");
      cJSON_AddStringToObject(o, "host", row[5] ? row[5] : "");
      cJSON_AddNumberToObject(o, "port", row[6] ? (double)atol(row[6]) : 0);
      cJSON_AddStringToObject(o, "ssl", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "status", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "remark", row[9] ? row[9] : "");
      cJSON_AddStringToObject(o, "createTime", row[10] ? row[10] : "");
      cJSON_AddStringToObject(o, "updateTime", row[11] ? row[11] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

db_result_t db_mail_account_add_or_update(long id, const char *name, const char *mail, const char *username,
                                          const char *password, bool keep_password, const char *host, long port,
                                          const char *ssl, const char *status, const char *remark, const char *cu_by) {
  db_result_t out = { 0 };
  db_lock();
  bool is_update = id > 0;

  if (is_update) {
    char chk[128];
    snprintf(chk, sizeof(chk), "SELECT id FROM mail_account WHERE id=%ld LIMIT 1", id);
    MYSQL_RES *cr = q(chk);
    bool found = false;
    if (cr) { found = mysql_fetch_row(cr) != NULL; mysql_free_result(cr); }
    if (!found) { snprintf(out.err, sizeof(out.err), "账号不存在"); db_unlock(); return out; }
  }

  char now[32];
  utc_now(now, sizeof(now));
  char *name_e = db_escape_dup(name ? name : "");
  char *mail_e = db_escape_dup(mail ? mail : "");
  char *user_e = db_escape_dup(username ? username : "");
  char *pwd_e = db_escape_dup(password ? password : "");
  char *host_e = db_escape_dup(host ? host : "");
  char *ssl_e = db_escape_dup((ssl && ssl[0]) ? ssl : "1");
  char *status_e = db_escape_dup((status && status[0]) ? status : "0");
  char *remark_e = db_escape_dup(remark ? remark : "");
  char *by_e = db_escape_dup(cu_by ? cu_by : "");
  if (!name_e || !mail_e || !user_e || !pwd_e || !host_e || !ssl_e || !status_e || !remark_e || !by_e) {
    free(name_e); free(mail_e); free(user_e); free(pwd_e); free(host_e); free(ssl_e); free(status_e); free(remark_e); free(by_e);
    snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }

  size_t sqlsize = strlen(name_e) + strlen(mail_e) + strlen(user_e) + strlen(pwd_e) + strlen(host_e) +
                   strlen(ssl_e) + strlen(status_e) + strlen(remark_e) + strlen(by_e) + 512;
  char *sql = malloc(sqlsize);
  if (!sql) {
    free(name_e); free(mail_e); free(user_e); free(pwd_e); free(host_e); free(ssl_e); free(status_e); free(remark_e); free(by_e);
    snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }
  if (is_update) {
    // keep_password=true（脱敏占位/空）→ 不更新 password 列，保留原值
    if (keep_password) {
      snprintf(sql, sqlsize,
        "UPDATE mail_account SET name='%s', mail='%s', username='%s', host='%s', port=%ld, "
        "`ssl`='%s', status='%s', update_by='%s', update_time='%s' WHERE id=%ld",
        name_e, mail_e, user_e, host_e, port, ssl_e, status_e, by_e, now, id);
    } else {
      snprintf(sql, sqlsize,
        "UPDATE mail_account SET name='%s', mail='%s', username='%s', password='%s', host='%s', port=%ld, "
        "`ssl`='%s', status='%s', update_by='%s', update_time='%s' WHERE id=%ld",
        name_e, mail_e, user_e, pwd_e, host_e, port, ssl_e, status_e, by_e, now, id);
    }
    if (exec_sql(sql) < 0) { snprintf(out.err, sizeof(out.err), "更新失败"); goto fail; }
    out.affected = id;
  } else {
    snprintf(sql, sqlsize,
      "INSERT INTO mail_account (name, mail, username, password, host, port, `ssl`, status, remark, "
      "create_by, update_by, create_time, update_time) "
      "VALUES ('%s', '%s', '%s', '%s', '%s', %ld, '%s', '%s', '%s', '%s', '%s', '%s', '%s')",
      name_e, mail_e, user_e, pwd_e, host_e, port, ssl_e, status_e, remark_e, by_e, by_e, now, now);
    if (exec_sql(sql) < 0) { snprintf(out.err, sizeof(out.err), "新增失败"); goto fail; }
    out.affected = (long)mysql_insert_id(db_conn());
  }
  free(name_e); free(mail_e); free(user_e); free(pwd_e); free(host_e); free(ssl_e); free(status_e); free(remark_e); free(by_e); free(sql);
  db_unlock();
  out.ok = true;
  return out;
fail:
  free(name_e); free(mail_e); free(user_e); free(pwd_e); free(host_e); free(ssl_e); free(status_e); free(remark_e); free(by_e); free(sql);
  db_unlock();
  return out;
}

db_result_t db_mail_account_delete(const long *ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  build_in(in, sizeof(in), ids, count);
  char sql[4300];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM mail_account WHERE id IN %s", in);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

// ========== 模板 ==========

char *db_mail_template_list_json(const char *code, const char *status, int page_num, int page_size) {
  char where[768];
  int woff = 0;
  db_lock();
  woff += snprintf(where + woff, sizeof(where) - woff, "1=1");
  if (code && code[0]) {
    char *esc = db_escape_dup(code);
    if (esc) {
      int n = snprintf(where + woff, sizeof(where) - woff, " AND code LIKE '%%%s%%'", esc);
      if (n > 0) { woff += n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (status && status[0]) {
    char *esc = db_escape_dup(status);
    if (esc) {
      int n = snprintf(where + woff, sizeof(where) - woff, " AND status='%s'", esc);
      if (n > 0) { woff += n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }

  long total = 0;
  char csql[900];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM mail_template WHERE %s", where);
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
    "SELECT id, code, name, nickname, title, content, account_id, status, remark, create_time, update_time "
    "FROM mail_template WHERE %s ORDER BY create_time ASC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "code", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "name", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "nickname", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "title", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "content", row[5] ? row[5] : "");
      cJSON_AddNumberToObject(o, "accountId", row[6] ? (double)atol(row[6]) : 0);
      cJSON_AddStringToObject(o, "status", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "remark", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "createTime", row[9] ? row[9] : "");
      cJSON_AddStringToObject(o, "updateTime", row[10] ? row[10] : "");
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

char *db_mail_template_one_json(long id) {
  char sql[512];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT id, code, name, nickname, title, content, account_id, status, remark, create_time, update_time "
    "FROM mail_template WHERE id=%ld LIMIT 1", id);
  cJSON *o = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "code", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "name", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "nickname", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "title", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "content", row[5] ? row[5] : "");
      cJSON_AddNumberToObject(o, "accountId", row[6] ? (double)atol(row[6]) : 0);
      cJSON_AddStringToObject(o, "status", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "remark", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "createTime", row[9] ? row[9] : "");
      cJSON_AddStringToObject(o, "updateTime", row[10] ? row[10] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

bool db_mail_template_code_exists(const char *code, long exclude_id) {
  if (!code || !code[0]) return false;
  char sql[512];
  db_lock();
  char *esc = db_escape_dup(code);
  if (!esc) { db_unlock(); return false; }
  if (exclude_id > 0)
    snprintf(sql, sizeof(sql), "SELECT id FROM mail_template WHERE code='%s' AND id<>%ld LIMIT 1", esc, exclude_id);
  else
    snprintf(sql, sizeof(sql), "SELECT id FROM mail_template WHERE code='%s' LIMIT 1", esc);
  free(esc);
  bool exists = false;
  MYSQL_RES *res = q(sql);
  if (res) { exists = mysql_fetch_row(res) != NULL; mysql_free_result(res); }
  db_unlock();
  return exists;
}

db_result_t db_mail_template_add_or_update(long id, const char *code, const char *name, const char *nickname,
                                           const char *title, const char *content, long account_id,
                                           const char *status, const char *remark, const char *cu_by) {
  db_result_t out = { 0 };
  db_lock();
  bool is_update = id > 0;

  if (is_update) {
    char chk[128];
    snprintf(chk, sizeof(chk), "SELECT id FROM mail_template WHERE id=%ld LIMIT 1", id);
    MYSQL_RES *cr = q(chk);
    bool found = false;
    if (cr) { found = mysql_fetch_row(cr) != NULL; mysql_free_result(cr); }
    if (!found) { snprintf(out.err, sizeof(out.err), "模板不存在"); db_unlock(); return out; }
  }

  char now[32];
  utc_now(now, sizeof(now));
  char *code_e = db_escape_dup(code ? code : "");
  char *name_e = db_escape_dup(name ? name : "");
  char *nick_e = db_escape_dup(nickname ? nickname : "");
  char *title_e = db_escape_dup(title ? title : "");
  char *status_e = db_escape_dup((status && status[0]) ? status : "0");
  char *remark_e = db_escape_dup(remark ? remark : "");
  char *by_e = db_escape_dup(cu_by ? cu_by : "");
  char *content_e = db_escape_dup(content ? content : "");
  if (!code_e || !name_e || !nick_e || !title_e || !status_e || !remark_e || !by_e || !content_e) {
    free(code_e); free(name_e); free(nick_e); free(title_e); free(status_e); free(remark_e); free(by_e); free(content_e);
    snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }

  size_t sqlsize = strlen(code_e) + strlen(name_e) + strlen(nick_e) + strlen(title_e) + strlen(content_e) +
                   strlen(status_e) + strlen(remark_e) + strlen(by_e) + 512;
  char *sql = malloc(sqlsize);
  if (!sql) {
    free(code_e); free(name_e); free(nick_e); free(title_e); free(status_e); free(remark_e); free(by_e); free(content_e);
    snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }

  if (is_update) {
    snprintf(sql, sqlsize,
      "UPDATE mail_template SET code='%s', name='%s', nickname='%s', title='%s', content='%s', "
      "account_id=%ld, status='%s', update_by='%s', update_time='%s' WHERE id=%ld",
      code_e, name_e, nick_e, title_e, content_e, account_id, status_e, by_e, now, id);
    if (exec_sql(sql) < 0) { snprintf(out.err, sizeof(out.err), "更新失败"); goto fail; }
    out.affected = id;
  } else {
    snprintf(sql, sqlsize,
      "INSERT INTO mail_template (code, name, nickname, title, content, account_id, status, remark, "
      "create_by, update_by, create_time, update_time) "
      "VALUES ('%s', '%s', '%s', '%s', '%s', %ld, '%s', '%s', '%s', '%s', '%s', '%s')",
      code_e, name_e, nick_e, title_e, content_e, account_id, status_e, remark_e, by_e, by_e, now, now);
    if (exec_sql(sql) < 0) { snprintf(out.err, sizeof(out.err), "新增失败"); goto fail; }
    out.affected = (long)mysql_insert_id(db_conn());
  }
  free(code_e); free(name_e); free(nick_e); free(title_e); free(status_e); free(remark_e); free(by_e); free(content_e); free(sql);
  db_unlock();
  out.ok = true;
  return out;
fail:
  free(code_e); free(name_e); free(nick_e); free(title_e); free(status_e); free(remark_e); free(by_e); free(content_e); free(sql);
  db_unlock();
  return out;
}

db_result_t db_mail_template_delete(const long *ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  build_in(in, sizeof(in), ids, count);
  char sql[4300];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM mail_template WHERE id IN %s", in);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

// ========== 日志 / 发送 ==========

char *db_mail_log_list_json(const char *to_mail, const char *send_status, int page_num, int page_size) {
  char where[768];
  int woff = 0;
  db_lock();
  woff += snprintf(where + woff, sizeof(where) - woff, "1=1");
  if (to_mail && to_mail[0]) {
    char *esc = db_escape_dup(to_mail);
    if (esc) {
      int n = snprintf(where + woff, sizeof(where) - woff, " AND to_mail LIKE '%%%s%%'", esc);
      if (n > 0) { woff += n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (send_status && send_status[0]) {
    char *esc = db_escape_dup(send_status);
    if (esc) {
      int n = snprintf(where + woff, sizeof(where) - woff, " AND send_status='%s'", esc);
      if (n > 0) { woff += n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }

  long total = 0;
  char csql[900];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM mail_log WHERE %s", where);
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
    "SELECT id, account_id, template_id, template_code, to_mail, title, content, send_status, error_msg, create_time "
    "FROM mail_log WHERE %s ORDER BY id DESC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddNumberToObject(o, "accountId", row[1] ? (double)atol(row[1]) : 0);
      cJSON_AddNumberToObject(o, "templateId", row[2] ? (double)atol(row[2]) : 0);
      cJSON_AddStringToObject(o, "templateCode", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "toMail", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "title", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "content", row[6] ? row[6] : "");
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

mail_template_row_t db_mail_template_by_code(const char *code) {
  mail_template_row_t out = { 0 };
  if (!code || !code[0]) return out;
  char sql[512];
  db_lock();
  char *esc = db_escape_dup(code);
  if (!esc) { db_unlock(); return out; }
  snprintf(sql, sizeof(sql),
    "SELECT id, account_id, nickname, title, content FROM mail_template WHERE code='%s' AND status='0' LIMIT 1", esc);
  free(esc);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      out.found = true;
      out.id = row[0] ? atol(row[0]) : 0;
      out.account_id = row[1] ? atol(row[1]) : 0;
      if (row[2]) { strncpy(out.nickname, row[2], sizeof(out.nickname) - 1); }
      if (row[3]) { strncpy(out.title, row[3], sizeof(out.title) - 1); }
      out.content = strdup(row[4] ? row[4] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  return out;
}

mail_account_row_t db_mail_account_by_id(long id) {
  mail_account_row_t out = { 0 };
  char sql[256];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT id, mail, username, password, host, port, `ssl` FROM mail_account WHERE id=%ld AND status='0' LIMIT 1", id);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      out.found = true;
      out.id = row[0] ? atol(row[0]) : 0;
      if (row[1]) strncpy(out.mail, row[1], sizeof(out.mail) - 1);
      if (row[2]) strncpy(out.username, row[2], sizeof(out.username) - 1);
      if (row[3]) strncpy(out.password, row[3], sizeof(out.password) - 1);
      if (row[4]) strncpy(out.host, row[4], sizeof(out.host) - 1);
      out.port = row[5] ? atol(row[5]) : 0;
      if (row[6]) strncpy(out.ssl, row[6], sizeof(out.ssl) - 1);
    }
    mysql_free_result(res);
  }
  db_unlock();
  return out;
}

long db_mail_log_insert(long account_id, long template_id, const char *template_code, const char *to_mail,
                        const char *title, const char *content, const char *send_status, const char *error_msg) {
  char now[32];
  utc_now(now, sizeof(now));
  db_lock();
  char *code_e = db_escape_dup(template_code ? template_code : "");
  char *to_e = db_escape_dup(to_mail ? to_mail : "");
  char *title_e = db_escape_dup(title ? title : "");
  char *status_e = db_escape_dup((send_status && send_status[0]) ? send_status : "2");
  // error_msg 截断 512（对齐 NestJS slice(0,512)）
  char err_trunc[513];
  snprintf(err_trunc, sizeof(err_trunc), "%s", error_msg ? error_msg : "");
  char *err_e = db_escape_dup(err_trunc);
  char *content_e = db_escape_dup(content ? content : "");
  if (!code_e || !to_e || !title_e || !status_e || !err_e || !content_e) {
    free(code_e); free(to_e); free(title_e); free(status_e); free(err_e); free(content_e);
    db_unlock(); return -1;
  }

  size_t sqlsize = strlen(code_e) + strlen(to_e) + strlen(title_e) + strlen(content_e) +
                   strlen(status_e) + strlen(err_e) + 512;
  char *sql = malloc(sqlsize);
  if (!sql) {
    free(code_e); free(to_e); free(title_e); free(status_e); free(err_e); free(content_e);
    db_unlock(); return -1;
  }
  snprintf(sql, sqlsize,
    "INSERT INTO mail_log (account_id, template_id, template_code, to_mail, title, content, send_status, error_msg, create_time) "
    "VALUES (%ld, %ld, '%s', '%s', '%s', '%s', '%s', '%s', '%s')",
    account_id, template_id, code_e, to_e, title_e, content_e, status_e, err_e, now);
  long ins = -1;
  if (exec_sql(sql) >= 0) ins = (long)mysql_insert_id(db_conn());
  free(code_e); free(to_e); free(title_e); free(status_e); free(err_e); free(content_e); free(sql);
  db_unlock();
  return ins;
}
