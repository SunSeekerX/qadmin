// sensitive_word 敏感词 CRUD + 启用词查询实现（db_sword.h 声明的落地）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 列名/逻辑逐字对齐 NestJS sys_sensitive_word.service.ts；sensitive_word 无 del_flag，硬删除
// 全局共享表（无 tenant_id 列），不做租户过滤
#include "modules/system/db_sword.h"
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
    log_error("db_sword", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，返回受影响行数；失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_sword", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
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

// 拼一行 JSON（全列，对齐 NestJS 实体字段：version 已移除不输出）
static cJSON *row_to_json(MYSQL_ROW row) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
  cJSON_AddStringToObject(o, "word", row[1] ? row[1] : "");
  cJSON_AddStringToObject(o, "status", row[2] ? row[2] : "");
  cJSON_AddStringToObject(o, "createTime", row[3] ? row[3] : "");
  cJSON_AddStringToObject(o, "updateTime", row[4] ? row[4] : "");
  cJSON_AddStringToObject(o, "createBy", row[5] ? row[5] : "");
  cJSON_AddStringToObject(o, "updateBy", row[6] ? row[6] : "");
  cJSON_AddStringToObject(o, "remark", row[7] ? row[7] : "");
  return o;
}

// ========== 列表分页 ==========

char *db_sword_list_json(const char *word, const char *status, int page_num, int page_size) {
  char where[768];
  int woff = 0;

  db_lock();
  woff += snprintf(where + woff, sizeof(where) - woff, "1=1");
  if (word && word[0]) {
    char *esc = db_escape_dup(word);
    if (esc) {
      int n = snprintf(where + woff, sizeof(where) - woff, " AND word LIKE '%%%s%%'", esc);
      // snprintf 返回「本应写入」长度，超长时钳制 woff 防下一次 sizeof-woff 下溢越界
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

  // total
  long total = 0;
  char csql[900];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM sensitive_word WHERE %s", where);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  // rows（ORDER BY create_time ASC 对齐 NestJS order: { createTime: 1 }）
  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[1100];
  snprintf(sql, sizeof(sql),
    "SELECT id, word, status, create_time, update_time, create_by, update_by, remark "
    "FROM sensitive_word WHERE %s ORDER BY create_time ASC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) cJSON_AddItemToArray(rows, row_to_json(row));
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

// ========== 单条 findById ==========

char *db_sword_one_json(long id) {
  char sql[512];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT id, word, status, create_time, update_time, create_by, update_by, remark "
    "FROM sensitive_word WHERE id=%ld LIMIT 1", id);
  cJSON *o = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) o = row_to_json(row);
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

// ========== 新增 ==========

db_result_t db_sword_add(const char *word, const char *status, const char *remark) {
  db_result_t out = { 0 };
  db_lock();

  char now[32];
  utc_now(now, sizeof(now));
  char *word_esc = db_escape_dup(word ? word : "");
  char *status_esc = db_escape_dup((status && status[0]) ? status : "0");
  char *remark_esc = db_escape_dup(remark ? remark : "");
  if (!word_esc || !status_esc || !remark_esc) {
    free(word_esc); free(status_esc); free(remark_esc);
    snprintf(out.err, sizeof(out.err), "新增失败");
    db_unlock();
    return out;
  }

  size_t sql_cap = strlen(word_esc) + strlen(status_esc) + strlen(remark_esc) + 256;
  char *sql = malloc(sql_cap);
  if (!sql) {
    free(word_esc); free(status_esc); free(remark_esc);
    snprintf(out.err, sizeof(out.err), "新增失败");
    db_unlock();
    return out;
  }
  snprintf(sql, sql_cap,
    "INSERT INTO sensitive_word (word, status, remark, create_by, update_by, create_time, update_time) "
    "VALUES ('%s', '%s', '%s', '', '', '%s', '%s')",
    word_esc, status_esc, remark_esc, now, now);
  int rc = exec_sql(sql);
  free(word_esc); free(status_esc); free(remark_esc); free(sql);
  if (rc < 0) {
    snprintf(out.err, sizeof(out.err), "新增失败");
    db_unlock();
    return out;
  }
  out.affected = (long)mysql_insert_id(db_conn());
  db_unlock();
  out.ok = true;
  return out;
}

// ========== 编辑 ==========

db_result_t db_sword_update(long id, const char *word, const char *status) {
  db_result_t out = { 0 };
  db_lock();

  // 存在性校验
  char chk[128];
  snprintf(chk, sizeof(chk), "SELECT id FROM sensitive_word WHERE id=%ld LIMIT 1", id);
  bool found = false;
  MYSQL_RES *cres = q(chk);
  if (cres) {
    if (mysql_fetch_row(cres)) found = true;
    mysql_free_result(cres);
  }
  if (!found) {
    snprintf(out.err, sizeof(out.err), "敏感词不存在");
    db_unlock();
    return out;
  }

  char now[32];
  utc_now(now, sizeof(now));
  char *word_esc = db_escape_dup(word ? word : "");
  char *status_esc = db_escape_dup((status && status[0]) ? status : "0");
  if (!word_esc || !status_esc) {
    free(word_esc); free(status_esc);
    snprintf(out.err, sizeof(out.err), "更新失败");
    db_unlock();
    return out;
  }

  size_t sql_cap = strlen(word_esc) + strlen(status_esc) + 256;
  char *sql = malloc(sql_cap);
  if (!sql) {
    free(word_esc); free(status_esc);
    snprintf(out.err, sizeof(out.err), "更新失败");
    db_unlock();
    return out;
  }
  snprintf(sql, sql_cap,
    "UPDATE sensitive_word SET word='%s', status='%s', update_time='%s' WHERE id=%ld",
    word_esc, status_esc, now, id);
  int rc = exec_sql(sql);
  free(word_esc); free(status_esc); free(sql);
  if (rc < 0) {
    snprintf(out.err, sizeof(out.err), "更新失败");
    db_unlock();
    return out;
  }
  out.affected = id;
  db_unlock();
  out.ok = true;
  return out;
}

// ========== 删除（硬删，IN 一条 SQL）==========

db_result_t db_sword_delete(const long *ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  // 每个 id 最多 21 字节（long 十进制 20 + 逗号），动态分配避免定长截断（对齐 NestJS In(idArr) 无上限）
  size_t in_cap = (size_t)count * 21 + 3;
  char *in = malloc(in_cap);
  if (!in) { snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  int off = snprintf(in, in_cap, "(");
  for (int i = 0; i < count; i++) off += snprintf(in + off, in_cap - off, "%s%ld", i ? "," : "", ids[i]);
  snprintf(in + off, in_cap - off, ")");

  size_t sql_cap = in_cap + 64;
  char *sql = malloc(sql_cap);
  if (!sql) { free(in); snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  db_lock();
  snprintf(sql, sql_cap, "DELETE FROM sensitive_word WHERE id IN %s", in);
  int aff = exec_sql(sql);
  db_unlock();
  free(in); free(sql);
  if (aff < 0) {
    snprintf(out.err, sizeof(out.err), "删除失败");
    return out;
  }
  out.ok = true;
  out.affected = aff;
  return out;
}

// ========== 启用词列表（供构建检测 trie）==========

char **db_sword_enabled_words(int *out_count) {
  *out_count = 0;
  db_lock();
  MYSQL_RES *res = q("SELECT word FROM sensitive_word WHERE status='0'");
  if (!res) {
    db_unlock();
    return NULL;
  }
  int n = (int)mysql_num_rows(res);
  char **words = NULL;
  if (n > 0) {
    words = malloc(sizeof(char *) * n);
    if (!words) {
      mysql_free_result(res);
      db_unlock();
      return NULL;
    }
    int i = 0;
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && i < n) words[i++] = strdup(row[0] ? row[0] : "");
    *out_count = i;
  }
  mysql_free_result(res);
  db_unlock();
  return words;
}
