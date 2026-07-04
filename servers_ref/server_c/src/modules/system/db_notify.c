// 站内信 notify_template / notify_message CRUD 实现（db_notify.h 声明的落地）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 列名/逻辑逐字对齐 NestJS sys_notify.service.ts；这两表无 del_flag/tenant_id，硬删除、不做租户过滤
#include "modules/system/db_notify.h"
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
    log_error("db_notify", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，返回受影响行数；失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_notify", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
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

// 拼接 id 列表为 "(1,2,3)"（程序数据，无需转义）
static void build_in(char *buf, int size, const long *ids, int count) {
  int off = snprintf(buf, size, "(");
  for (int i = 0; i < count; i++) off += snprintf(buf + off, size - off, "%s%ld", i ? "," : "", ids[i]);
  snprintf(buf + off, size - off, ")");
}

// ========== 模板列表 ==========

char *db_notify_template_list_json(const char *name, const char *code, const char *status,
                                   int page_num, int page_size) {
  char where[1024];
  int woff = 0;
  db_lock();
  woff += snprintf(where + woff, sizeof(where) - woff, "1=1");
  if (name && name[0]) {
    char *esc = db_escape_dup(name);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND name LIKE '%%%s%%'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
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
  char csql[1200];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM notify_template WHERE %s", where);
  MYSQL_RES *cres = q(csql);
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
    "SELECT id, name, code, nickname, content, type, status, create_time "
    "FROM notify_template WHERE %s ORDER BY create_time ASC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "code", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "nickname", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "content", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "type", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "status", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "createTime", row[7] ? row[7] : "");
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

// ========== 单模板 ==========

char *db_notify_template_one_json(long id) {
  char sql[512];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT id, name, code, nickname, content, type, status, create_time, update_time, remark "
    "FROM notify_template WHERE id=%ld LIMIT 1", id);
  cJSON *o = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "code", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "nickname", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "content", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "type", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "status", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "createTime", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "updateTime", row[8] ? row[8] : "");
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

// 模板 code 是否存在（exclude_id>0 排除自身）。调用方持锁
static bool template_code_exists(const char *code, long exclude_id) {
  char *esc = db_escape_dup(code ? code : "");
  if (!esc) return false;
  char sql[512];
  if (exclude_id > 0)
    snprintf(sql, sizeof(sql), "SELECT id FROM notify_template WHERE code='%s' AND id<>%ld LIMIT 1", esc, exclude_id);
  else
    snprintf(sql, sizeof(sql), "SELECT id FROM notify_template WHERE code='%s' LIMIT 1", esc);
  free(esc);
  bool exists = false;
  MYSQL_RES *res = q(sql);
  if (res) {
    if (mysql_fetch_row(res)) exists = true;
    mysql_free_result(res);
  }
  return exists;
}

// ========== 新增模板 ==========

db_result_t db_notify_template_add(const char *name, const char *code, const char *nickname,
                                   const char *content, const char *type, const char *status,
                                   const char *cu_by) {
  db_result_t out = { 0 };
  db_lock();
  if (template_code_exists(code, 0)) {
    snprintf(out.err, sizeof(out.err), "模板编码已存在");
    db_unlock();
    return out;
  }

  char now[32];
  utc_now(now, sizeof(now));
  // type/status 来自 body 无长度校验(server_c 不做 DTO 校验)，须堆转义防定长栈溢出
  char *type_esc = db_escape_dup((type && type[0]) ? type : "system");
  char *status_esc = db_escape_dup((status && status[0]) ? status : "0");
  char *name_esc = db_escape_dup(name ? name : "");
  char *code_esc = db_escape_dup(code ? code : "");
  char *nick_esc = db_escape_dup(nickname ? nickname : "");
  char *by_esc = db_escape_dup(cu_by ? cu_by : "");
  if (!type_esc || !status_esc || !name_esc || !code_esc || !nick_esc || !by_esc) {
    free(type_esc); free(status_esc); free(name_esc); free(code_esc); free(nick_esc); free(by_esc);
    snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }

  const char *content_in = content ? content : "";
  size_t clen = strlen(content_in);
  char *content_esc = malloc(clen * 2 + 1);
  if (!content_esc) {
    free(type_esc); free(status_esc); free(name_esc); free(code_esc); free(nick_esc); free(by_esc);
    snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }
  db_escape(content_esc, content_in);

  size_t sqlsize = clen * 2 + 1024;
  char *sql = malloc(sqlsize);
  if (!sql) {
    free(type_esc); free(status_esc); free(name_esc); free(code_esc); free(nick_esc); free(by_esc);
    free(content_esc); snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }
  snprintf(sql, sqlsize,
    "INSERT INTO notify_template (name, code, nickname, content, type, status, create_by, update_by, create_time, update_time) "
    "VALUES ('%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s')",
    name_esc, code_esc, nick_esc, content_esc, type_esc, status_esc, by_esc, by_esc, now, now);
  if (exec_sql(sql) < 0) {
    snprintf(out.err, sizeof(out.err), "新增失败");
    free(type_esc); free(status_esc); free(name_esc); free(code_esc); free(nick_esc); free(by_esc);
    free(content_esc); free(sql); db_unlock();
    return out;
  }
  out.affected = (long)mysql_insert_id(db_conn());
  free(type_esc); free(status_esc); free(name_esc); free(code_esc); free(nick_esc); free(by_esc);
  free(content_esc); free(sql);
  db_unlock();
  out.ok = true;
  return out;
}

// ========== 编辑模板 ==========

db_result_t db_notify_template_update(long id, const char *name, const char *code, const char *nickname,
                                      const char *content, const char *type, const char *status,
                                      const char *update_by) {
  db_result_t out = { 0 };
  db_lock();

  char chk[128];
  snprintf(chk, sizeof(chk), "SELECT id FROM notify_template WHERE id=%ld LIMIT 1", id);
  MYSQL_RES *cres = q(chk);
  bool found = false;
  if (cres) { if (mysql_fetch_row(cres)) found = true; mysql_free_result(cres); }
  if (!found) { snprintf(out.err, sizeof(out.err), "模板不存在"); db_unlock(); return out; }

  char now[32];
  utc_now(now, sizeof(now));
  // type/status 来自 body 无长度校验(server_c 不做 DTO 校验)，须堆转义防定长栈溢出
  char *type_esc = db_escape_dup((type && type[0]) ? type : "system");
  char *status_esc = db_escape_dup((status && status[0]) ? status : "0");
  char *name_esc = db_escape_dup(name ? name : "");
  char *code_esc = db_escape_dup(code ? code : "");
  char *nick_esc = db_escape_dup(nickname ? nickname : "");
  char *by_esc = db_escape_dup(update_by ? update_by : "");
  if (!type_esc || !status_esc || !name_esc || !code_esc || !nick_esc || !by_esc) {
    free(type_esc); free(status_esc); free(name_esc); free(code_esc); free(nick_esc); free(by_esc);
    snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }

  const char *content_in = content ? content : "";
  size_t clen = strlen(content_in);
  char *content_esc = malloc(clen * 2 + 1);
  if (!content_esc) {
    free(type_esc); free(status_esc); free(name_esc); free(code_esc); free(nick_esc); free(by_esc);
    snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }
  db_escape(content_esc, content_in);

  size_t sqlsize = clen * 2 + 1024;
  char *sql = malloc(sqlsize);
  if (!sql) {
    free(type_esc); free(status_esc); free(name_esc); free(code_esc); free(nick_esc); free(by_esc);
    free(content_esc); snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }
  snprintf(sql, sqlsize,
    "UPDATE notify_template SET name='%s', code='%s', nickname='%s', content='%s', type='%s', "
    "status='%s', update_by='%s', update_time='%s' WHERE id=%ld",
    name_esc, code_esc, nick_esc, content_esc, type_esc, status_esc, by_esc, now, id);
  if (exec_sql(sql) < 0) {
    snprintf(out.err, sizeof(out.err), "更新失败");
    free(type_esc); free(status_esc); free(name_esc); free(code_esc); free(nick_esc); free(by_esc);
    free(content_esc); free(sql); db_unlock();
    return out;
  }
  free(type_esc); free(status_esc); free(name_esc); free(code_esc); free(nick_esc); free(by_esc);
  free(content_esc); free(sql);
  db_unlock();
  out.ok = true;
  out.affected = id;
  return out;
}

// ========== 删除模板 ==========

db_result_t db_notify_template_delete(const long *ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  build_in(in, sizeof(in), ids, count);
  char sql[4400];
  snprintf(sql, sizeof(sql), "DELETE FROM notify_template WHERE id IN %s", in);
  db_lock();
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

// ========== 发送（模板渲染 {key} → params，缺失保留占位）==========

// 纯函数：把 content 中的 {key} 替换为 params 对应值。返回 malloc 串，调用方 free
static char *render(const char *content, cJSON *params) {
  size_t cap = strlen(content) + 256;
  char *out = malloc(cap);
  if (!out) return NULL;
  size_t o = 0;
  const char *p = content;
  while (*p) {
    if (*p == '{') {
      const char *end = strchr(p, '}');
      if (end) {
        // 提取 key（仅 \w 字符，对齐 NestJS /\{(\w+)\}/）
        size_t klen = (size_t)(end - p - 1);
        char key[64];
        bool valid = klen > 0 && klen < sizeof(key);
        for (size_t i = 0; valid && i < klen; i++) {
          char c = p[1 + i];
          if (!(c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) valid = false;
          else key[i] = c;
        }
        if (valid) {
          key[klen] = '\0';
          cJSON *v = params ? cJSON_GetObjectItem(params, key) : NULL;
          char numbuf[64];
          const char *rep = NULL;
          if (cJSON_IsString(v)) rep = v->valuestring;
          else if (cJSON_IsNumber(v)) { snprintf(numbuf, sizeof(numbuf), "%g", v->valuedouble); rep = numbuf; }
          if (rep) {
            size_t rlen = strlen(rep);
            while (o + rlen + 1 > cap) { cap *= 2; char *t = realloc(out, cap); if (!t) { free(out); return NULL; } out = t; }
            memcpy(out + o, rep, rlen); o += rlen;
            p = end + 1;
            continue;
          }
          // 缺失：原样保留占位 {key}
          size_t plen = (size_t)(end - p + 1);
          while (o + plen + 1 > cap) { cap *= 2; char *t = realloc(out, cap); if (!t) { free(out); return NULL; } out = t; }
          memcpy(out + o, p, plen); o += plen;
          p = end + 1;
          continue;
        }
      }
    }
    while (o + 2 > cap) { cap *= 2; char *t = realloc(out, cap); if (!t) { free(out); return NULL; } out = t; }
    out[o++] = *p++;
  }
  out[o] = '\0';
  return out;
}

db_result_t db_notify_send(const char *code, long user_id, const char *params_json) {
  db_result_t out = { 0 };
  cJSON *params = params_json ? cJSON_Parse(params_json) : NULL;
  db_lock();

  // 查模板（status='0'）
  char *code_esc = db_escape_dup(code ? code : "");
  if (!code_esc) { db_unlock(); if (params) cJSON_Delete(params); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
  char tsql[512];
  snprintf(tsql, sizeof(tsql),
    "SELECT id, nickname, content, type FROM notify_template WHERE code='%s' AND status='0' LIMIT 1", code_esc);
  free(code_esc);
  long tpl_id = 0;
  char nickname[128] = "", type[64] = "system";
  char *content = NULL;
  MYSQL_RES *res = q(tsql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      tpl_id = row[0] ? atol(row[0]) : 0;
      if (row[1]) snprintf(nickname, sizeof(nickname), "%s", row[1]);
      content = strdup(row[2] ? row[2] : "");
      if (row[3]) snprintf(type, sizeof(type), "%s", row[3]);
    }
    mysql_free_result(res);
  }
  if (!content) {
    db_unlock();
    if (params) cJSON_Delete(params);
    snprintf(out.err, sizeof(out.err), "通知模板[%s]不存在或已停用", code ? code : "");
    return out;
  }

  char *rendered = render(content, params);
  free(content);
  if (params) cJSON_Delete(params);
  if (!rendered) { db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }

  char now[32];
  utc_now(now, sizeof(now));
  char nick_esc[256], type_esc[128];
  db_escape(nick_esc, nickname);
  db_escape(type_esc, type);
  char *code_esc2 = db_escape_dup(code ? code : "");
  if (!code_esc2) { free(rendered); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }

  size_t rlen = strlen(rendered);
  char *rendered_esc = malloc(rlen * 2 + 1);
  if (!rendered_esc) { free(code_esc2); free(rendered); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
  db_escape(rendered_esc, rendered);
  free(rendered);

  size_t sqlsize = rlen * 2 + 1024;
  char *sql = malloc(sqlsize);
  if (!sql) { free(code_esc2); free(rendered_esc); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
  snprintf(sql, sqlsize,
    "INSERT INTO notify_message (user_id, template_id, template_code, template_nickname, template_content, "
    "template_type, read_status, create_time, update_time) "
    "VALUES (%ld, %ld, '%s', '%s', '%s', '%s', '0', '%s', '%s')",
    user_id, tpl_id, code_esc2, nick_esc, rendered_esc, type_esc, now, now);
  int aff = exec_sql(sql);
  free(code_esc2); free(rendered_esc); free(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "发送失败"); return out; }
  out.ok = true;
  return out;
}

// ========== 我的消息列表 ==========

char *db_notify_my_list_json(long user_id, const char *read_status, int page_num, int page_size) {
  char where[256];
  int woff = 0;
  db_lock();
  woff += snprintf(where + woff, sizeof(where) - woff, "user_id=%ld", user_id);
  if (read_status && read_status[0]) {
    char *esc = db_escape_dup(read_status);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND read_status='%s'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }

  long total = 0;
  char csql[512];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM notify_message WHERE %s", where);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[768];
  snprintf(sql, sizeof(sql),
    "SELECT id, user_id, template_id, template_code, template_nickname, template_content, template_type, "
    "read_status, read_time, create_time FROM notify_message WHERE %s ORDER BY id DESC LIMIT %d, %d",
    where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddNumberToObject(o, "userId", row[1] ? (double)atol(row[1]) : 0);
      cJSON_AddNumberToObject(o, "templateId", row[2] ? (double)atol(row[2]) : 0);
      cJSON_AddStringToObject(o, "templateCode", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "templateNickname", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "templateContent", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "templateType", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "readStatus", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "readTime", row[8] ? row[8] : "");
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

long db_notify_unread_count(long user_id) {
  char sql[256];
  db_lock();
  snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM notify_message WHERE user_id=%ld AND read_status='0'", user_id);
  long n = 0;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW r = mysql_fetch_row(res);
    if (r && r[0]) n = atol(r[0]);
    mysql_free_result(res);
  }
  db_unlock();
  return n;
}

db_result_t db_notify_mark_read(long user_id, const long *ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  build_in(in, sizeof(in), ids, count);
  char now[32];
  utc_now(now, sizeof(now));
  char sql[4600];
  db_lock();
  snprintf(sql, sizeof(sql),
    "UPDATE notify_message SET read_status='1', read_time='%s', update_time='%s' "
    "WHERE id IN %s AND user_id=%ld AND read_status='0'", now, now, in, user_id);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "操作失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

db_result_t db_notify_mark_all_read(long user_id) {
  db_result_t out = { 0 };
  char now[32];
  utc_now(now, sizeof(now));
  char sql[256];
  db_lock();
  snprintf(sql, sizeof(sql),
    "UPDATE notify_message SET read_status='1', read_time='%s', update_time='%s' "
    "WHERE user_id=%ld AND read_status='0'", now, now, user_id);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "操作失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

db_result_t db_notify_delete_message(long user_id, const long *ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  build_in(in, sizeof(in), ids, count);
  char sql[4400];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM notify_message WHERE id IN %s AND user_id=%ld", in, user_id);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}
