// 社交登录 social_client / social_user / social_user_bind CRUD 实现（db_social.h 声明的落地）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 列名/逻辑逐字对齐 NestJS sys_social.service.ts；这些表无 del_flag/tenant_id，硬删除、不做租户过滤
// client_secret 明文存储 + 出参打码 '******' 不回明文：共库部署下其他后端直接读该值发 OAuth，加密会致其他后端拿密文当 secret，社交登录失效。对齐 NestJS（@Sensitive 仅输出脱敏，无 encryptedColumn）
#include "modules/system/db_social.h"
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
    log_error("db_social", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，返回受影响行数；失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_social", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
    return -1;
  }
  return (int)mysql_affected_rows(c);
}

// UTC now "YYYY-MM-DD HH:MM:SS"（进程恒 UTC）
static void utc_now(char *out, int size) {
  time_t t = time(NULL);
  struct tm tmv;
  gmtime_r(&t, &tmv);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tmv);
}

// 编辑提交回传打码值(纯 * 串)或留空：视为不修改（对齐 NestJS isMaskedOrEmpty）
static bool is_masked_or_empty(const char *v) {
  if (!v || v[0] == '\0') return true;
  for (const char *p = v; *p; p++) if (*p != '*') return false;
  return true;
}

// ========== 客户端列表 ==========

char *db_social_client_list_json(const char *name, const char *status, int page_num, int page_size) {
  char where[512];
  int woff = 0;
  db_lock();
  woff += snprintf(where + woff, sizeof(where) - woff, "1=1");
  if (name && name[0]) {
    char *esc = db_escape_dup(name);
    if (esc) {
      int n = snprintf(where + woff, sizeof(where) - woff, " AND name LIKE '%%%s%%'", esc);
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
  char csql[768];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM social_client WHERE %s", where);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[1024];
  snprintf(sql, sizeof(sql),
    "SELECT id, name, type, client_id, authorize_url, token_url, user_info_url, scope, "
    "openid_field, nickname_field, avatar_field, status, create_time "
    "FROM social_client WHERE %s ORDER BY create_time ASC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "type", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "clientId", row[3] ? row[3] : "");
      // clientSecret 出参打码，不回明文（对齐 @Sensitive(password)）
      cJSON_AddStringToObject(o, "clientSecret", "******");
      cJSON_AddStringToObject(o, "authorizeUrl", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "tokenUrl", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "userInfoUrl", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "scope", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "openidField", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "nicknameField", row[9] ? row[9] : "");
      cJSON_AddStringToObject(o, "avatarField", row[10] ? row[10] : "");
      cJSON_AddStringToObject(o, "status", row[11] ? row[11] : "");
      cJSON_AddStringToObject(o, "createTime", row[12] ? row[12] : "");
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

// ========== 单客户端 ==========

char *db_social_client_one_json(long id) {
  char sql[768];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT id, name, type, client_id, authorize_url, token_url, user_info_url, scope, "
    "openid_field, nickname_field, avatar_field, status, create_time, update_time, remark "
    "FROM social_client WHERE id=%ld LIMIT 1", id);
  cJSON *o = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "type", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "clientId", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "clientSecret", "******");
      cJSON_AddStringToObject(o, "authorizeUrl", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "tokenUrl", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "userInfoUrl", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "scope", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "openidField", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "nicknameField", row[9] ? row[9] : "");
      cJSON_AddStringToObject(o, "avatarField", row[10] ? row[10] : "");
      cJSON_AddStringToObject(o, "status", row[11] ? row[11] : "");
      cJSON_AddStringToObject(o, "createTime", row[12] ? row[12] : "");
      cJSON_AddStringToObject(o, "updateTime", row[13] ? row[13] : "");
      cJSON_AddStringToObject(o, "remark", row[14] ? row[14] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

// ========== 新增客户端 ==========

db_result_t db_social_client_add(const char *name, const char *type, const char *client_id,
                                 const char *client_secret, const char *authorize_url, const char *token_url,
                                 const char *user_info_url, const char *scope, const char *openid_field,
                                 const char *nickname_field, const char *avatar_field, const char *status,
                                 const char *cu_by) {
  db_result_t out = { 0 };

  // client_secret 明文存储：共库部署下 NestJS/Go/Rust 等后端直接读该值发给 OAuth 平台，加密会致其他后端拿到密文当 secret，社交登录失效。仅输出脱敏（读取时打码），落库明文。对齐 NestJS 真值源（@Sensitive 仅输出脱敏，无 encryptedColumn）
  char now[32];
  utc_now(now, sizeof(now));
  db_lock();  // db_escape_dup 与 exec_sql 共享同一连接 + 同一把锁，须在锁内调用
  char *name_esc = db_escape_dup(name ? name : "");
  char *type_esc = db_escape_dup(type ? type : "");
  char *cid_esc = db_escape_dup(client_id ? client_id : "");
  char *secret_esc = db_escape_dup(client_secret ? client_secret : "");
  char *au_esc = db_escape_dup(authorize_url ? authorize_url : "");
  char *tu_esc = db_escape_dup(token_url ? token_url : "");
  char *uu_esc = db_escape_dup(user_info_url ? user_info_url : "");
  char *scope_esc = db_escape_dup(scope ? scope : "");
  char *of_esc = db_escape_dup((openid_field && openid_field[0]) ? openid_field : "id");
  char *nf_esc = db_escape_dup((nickname_field && nickname_field[0]) ? nickname_field : "name");
  char *af_esc = db_escape_dup((avatar_field && avatar_field[0]) ? avatar_field : "avatar_url");
  char *status_esc = db_escape_dup((status && status[0]) ? status : "0");
  char *by_esc = db_escape_dup(cu_by ? cu_by : "");
  if (!name_esc || !type_esc || !cid_esc || !secret_esc || !au_esc || !tu_esc || !uu_esc ||
      !scope_esc || !of_esc || !nf_esc || !af_esc || !status_esc || !by_esc) {
    free(name_esc); free(type_esc); free(cid_esc); free(secret_esc); free(au_esc); free(tu_esc);
    free(uu_esc); free(scope_esc); free(of_esc); free(nf_esc); free(af_esc); free(status_esc); free(by_esc);
    snprintf(out.err, sizeof(out.err), "新增失败"); db_unlock(); return out;
  }

  // 拼 SQL 长度随 URL 等输入变化，动态分配以容纳转义后的全部字段
  size_t sql_len = 512 + strlen(name_esc) + strlen(type_esc) + strlen(cid_esc) + strlen(secret_esc) +
                   strlen(au_esc) + strlen(tu_esc) + strlen(uu_esc) + strlen(scope_esc) +
                   strlen(of_esc) + strlen(nf_esc) + strlen(af_esc) + strlen(status_esc) + strlen(by_esc) * 2;
  char *sql = malloc(sql_len);
  if (!sql) {
    free(name_esc); free(type_esc); free(cid_esc); free(secret_esc); free(au_esc); free(tu_esc);
    free(uu_esc); free(scope_esc); free(of_esc); free(nf_esc); free(af_esc); free(status_esc); free(by_esc);
    snprintf(out.err, sizeof(out.err), "新增失败"); db_unlock(); return out;
  }
  snprintf(sql, sql_len,
    "INSERT INTO social_client (name, type, client_id, client_secret, authorize_url, token_url, user_info_url, "
    "scope, openid_field, nickname_field, avatar_field, status, create_by, update_by, create_time, update_time) "
    "VALUES ('%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s')",
    name_esc, type_esc, cid_esc, secret_esc, au_esc, tu_esc, uu_esc, scope_esc,
    of_esc, nf_esc, af_esc, status_esc, by_esc, by_esc, now, now);
  free(name_esc); free(type_esc); free(cid_esc); free(secret_esc); free(au_esc); free(tu_esc);
  free(uu_esc); free(scope_esc); free(of_esc); free(nf_esc); free(af_esc); free(status_esc); free(by_esc);

  if (exec_sql(sql) < 0) { snprintf(out.err, sizeof(out.err), "新增失败"); db_unlock(); free(sql); return out; }
  out.affected = (long)mysql_insert_id(db_conn());
  db_unlock();
  free(sql);
  out.ok = true;
  return out;
}

// 取客户端既有 client_secret（编辑保持原值用）。调用方持锁。found 写回
static char *fetch_existing_secret(long id, bool *found) {
  char sql[256];
  snprintf(sql, sizeof(sql), "SELECT client_secret FROM social_client WHERE id=%ld LIMIT 1", id);
  char *out = NULL;
  *found = false;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) { out = strdup(row[0] ? row[0] : ""); *found = true; }
    mysql_free_result(res);
  }
  return out;
}

// ========== 编辑客户端 ==========

db_result_t db_social_client_update(long id, const char *name, const char *type, const char *client_id,
                                    const char *client_secret, const char *authorize_url, const char *token_url,
                                    const char *user_info_url, const char *scope, const char *openid_field,
                                    const char *nickname_field, const char *avatar_field, const char *status,
                                    const char *update_by) {
  db_result_t out = { 0 };
  db_lock();

  bool found = false;
  char *existing = fetch_existing_secret(id, &found);
  if (!found) {
    if (existing) free(existing);
    snprintf(out.err, sizeof(out.err), "客户端配置不存在");
    db_unlock();
    return out;
  }

  // client_secret：打码/空 → 保持原值；否则存新明文（明文存储，理由见 add）
  char *secret_to_store;
  if (is_masked_or_empty(client_secret)) {
    secret_to_store = existing ? existing : strdup("");
  } else {
    secret_to_store = strdup(client_secret);
    if (existing) free(existing);
  }

  char now[32];
  utc_now(now, sizeof(now));
  char *name_esc = db_escape_dup(name ? name : "");
  char *type_esc = db_escape_dup(type ? type : "");
  char *cid_esc = db_escape_dup(client_id ? client_id : "");
  char *secret_esc = db_escape_dup(secret_to_store ? secret_to_store : "");
  char *au_esc = db_escape_dup(authorize_url ? authorize_url : "");
  char *tu_esc = db_escape_dup(token_url ? token_url : "");
  char *uu_esc = db_escape_dup(user_info_url ? user_info_url : "");
  char *scope_esc = db_escape_dup(scope ? scope : "");
  char *of_esc = db_escape_dup((openid_field && openid_field[0]) ? openid_field : "id");
  char *nf_esc = db_escape_dup((nickname_field && nickname_field[0]) ? nickname_field : "name");
  char *af_esc = db_escape_dup((avatar_field && avatar_field[0]) ? avatar_field : "avatar_url");
  char *status_esc = db_escape_dup((status && status[0]) ? status : "0");
  char *by_esc = db_escape_dup(update_by ? update_by : "");
  free(secret_to_store);
  if (!name_esc || !type_esc || !cid_esc || !secret_esc || !au_esc || !tu_esc || !uu_esc ||
      !scope_esc || !of_esc || !nf_esc || !af_esc || !status_esc || !by_esc) {
    free(name_esc); free(type_esc); free(cid_esc); free(secret_esc); free(au_esc); free(tu_esc);
    free(uu_esc); free(scope_esc); free(of_esc); free(nf_esc); free(af_esc); free(status_esc); free(by_esc);
    snprintf(out.err, sizeof(out.err), "更新失败"); db_unlock(); return out;
  }

  // 拼 SQL 长度随 URL 等输入变化，动态分配以容纳转义后的全部字段
  size_t sql_len = 512 + strlen(name_esc) + strlen(type_esc) + strlen(cid_esc) + strlen(secret_esc) +
                   strlen(au_esc) + strlen(tu_esc) + strlen(uu_esc) + strlen(scope_esc) +
                   strlen(of_esc) + strlen(nf_esc) + strlen(af_esc) + strlen(status_esc) + strlen(by_esc);
  char *sql = malloc(sql_len);
  if (!sql) {
    free(name_esc); free(type_esc); free(cid_esc); free(secret_esc); free(au_esc); free(tu_esc);
    free(uu_esc); free(scope_esc); free(of_esc); free(nf_esc); free(af_esc); free(status_esc); free(by_esc);
    snprintf(out.err, sizeof(out.err), "更新失败"); db_unlock(); return out;
  }
  snprintf(sql, sql_len,
    "UPDATE social_client SET name='%s', type='%s', client_id='%s', client_secret='%s', authorize_url='%s', "
    "token_url='%s', user_info_url='%s', scope='%s', openid_field='%s', nickname_field='%s', avatar_field='%s', "
    "status='%s', update_by='%s', update_time='%s' WHERE id=%ld",
    name_esc, type_esc, cid_esc, secret_esc, au_esc, tu_esc, uu_esc, scope_esc,
    of_esc, nf_esc, af_esc, status_esc, by_esc, now, id);
  free(name_esc); free(type_esc); free(cid_esc); free(secret_esc); free(au_esc); free(tu_esc);
  free(uu_esc); free(scope_esc); free(of_esc); free(nf_esc); free(af_esc); free(status_esc); free(by_esc);
  if (exec_sql(sql) < 0) { snprintf(out.err, sizeof(out.err), "更新失败"); db_unlock(); free(sql); return out; }
  db_unlock();
  free(sql);
  out.ok = true;
  out.affected = id;
  return out;
}

// ========== 删除客户端 ==========

db_result_t db_social_client_delete(const long *ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  int off = snprintf(in, sizeof(in), "(");
  for (int i = 0; i < count; i++) off += snprintf(in + off, sizeof(in) - off, "%s%ld", i ? "," : "", ids[i]);
  snprintf(in + off, sizeof(in) - off, ")");
  char sql[4400];
  snprintf(sql, sizeof(sql), "DELETE FROM social_client WHERE id IN %s", in);
  db_lock();
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

// ========== 启用客户端授权参数（构建 authorize-url 用）==========

bool db_social_client_authorize_params(const char *type, char *client_id, int cid_size,
                                       char *authorize_url, int au_size, char *scope, int scope_size) {
  char type_esc[128];
  bool found = false;
  db_lock();
  db_escape(type_esc, type ? type : "");
  char sql[512];
  snprintf(sql, sizeof(sql),
    "SELECT client_id, authorize_url, scope FROM social_client WHERE type='%s' AND status='0' LIMIT 1", type_esc);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      snprintf(client_id, cid_size, "%s", row[0] ? row[0] : "");
      snprintf(authorize_url, au_size, "%s", row[1] ? row[1] : "");
      snprintf(scope, scope_size, "%s", row[2] ? row[2] : "");
      found = true;
    }
    mysql_free_result(res);
  }
  db_unlock();
  return found;
}

// ========== 我的绑定 ==========

char *db_social_my_binds_json(long user_id) {
  char sql[384];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT id, user_id, client_type, social_user_id, create_time FROM social_user_bind "
    "WHERE user_id=%ld ORDER BY id DESC", user_id);
  cJSON *arr = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddNumberToObject(o, "userId", row[1] ? (double)atol(row[1]) : 0);
      cJSON_AddStringToObject(o, "clientType", row[2] ? row[2] : "");
      cJSON_AddNumberToObject(o, "socialUserId", row[3] ? (double)atol(row[3]) : 0);
      cJSON_AddStringToObject(o, "createTime", row[4] ? row[4] : "");
      cJSON_AddItemToArray(arr, o);
    }
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

db_result_t db_social_unbind(long user_id, const char *type) {
  db_result_t out = { 0 };
  char type_esc[128];
  db_lock();
  db_escape(type_esc, type ? type : "");
  char sql[256];
  snprintf(sql, sizeof(sql), "DELETE FROM social_user_bind WHERE user_id=%ld AND client_type='%s'", user_id, type_esc);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "解绑失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}
