// TLS 指纹配置 biz_tls_fingerprint_profile CRUD 实现（db_tls.h 声明的落地）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 列名/逻辑逐字对齐 NestJS tls_fingerprint.service.ts；该表为全局表，硬删除，无租户隔离
// JSON 列（alpn_protocols 等 Go utls uint16 数组）：读出时 cJSON_Parse 嵌为数组/对象，
//   写入仅处理 alpn_protocols（NestJS create/update DTO 仅含 alpnProtocols，其余 Go utls 列保持 DB 原值）
#include "modules_biz/proxy_pool/db_tls.h"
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
    log_error("db_tls", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，返回受影响行数；失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_tls", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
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

// JSON 列值嵌入对象 key（NULL/空 → JSON null；非法 JSON → null）
static void embed_json(cJSON *o, const char *key, const char *raw) {
  if (!raw || !raw[0]) { cJSON_AddNullToObject(o, key); return; }
  cJSON *v = cJSON_Parse(raw);
  cJSON_AddItemToObject(o, key, v ? v : cJSON_CreateNull());
}

// 把一行（全列 SELECT 的列序，见 SELECT_COLS）组装为实体对象
// 列序：create_time,update_time,create_by,update_by,remark,id,name,description,ciphers,
//   ecdh_curve,sigalgs,alpn_protocols,min_version,max_version,enable_grease,cipher_suites_raw,
//   curves_raw,point_formats,signature_algs_raw,supported_versions,key_share_groups,psk_modes,
//   extensions,is_builtin,status,sort
#define SELECT_COLS \
  "create_time, update_time, create_by, update_by, remark, id, name, description, ciphers, " \
  "ecdh_curve, sigalgs, alpn_protocols, min_version, max_version, enable_grease, cipher_suites_raw, " \
  "curves_raw, point_formats, signature_algs_raw, supported_versions, key_share_groups, psk_modes, " \
  "extensions, is_builtin, status, sort"

static cJSON *row_to_obj(MYSQL_ROW row) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "createTime", row[0] ? row[0] : "");
  cJSON_AddStringToObject(o, "updateTime", row[1] ? row[1] : "");
  cJSON_AddStringToObject(o, "createBy", row[2] ? row[2] : "");
  cJSON_AddStringToObject(o, "updateBy", row[3] ? row[3] : "");
  cJSON_AddStringToObject(o, "remark", row[4] ? row[4] : "");
  cJSON_AddNumberToObject(o, "id", row[5] ? (double)atol(row[5]) : 0);
  cJSON_AddStringToObject(o, "name", row[6] ? row[6] : "");
  cJSON_AddStringToObject(o, "description", row[7] ? row[7] : "");
  cJSON_AddStringToObject(o, "ciphers", row[8] ? row[8] : "");
  cJSON_AddStringToObject(o, "ecdhCurve", row[9] ? row[9] : "");
  cJSON_AddStringToObject(o, "sigalgs", row[10] ? row[10] : "");
  embed_json(o, "alpnProtocols", row[11]);
  cJSON_AddStringToObject(o, "minVersion", row[12] ? row[12] : "");
  cJSON_AddStringToObject(o, "maxVersion", row[13] ? row[13] : "");
  cJSON_AddNumberToObject(o, "enableGrease", row[14] ? (double)atol(row[14]) : 0);
  embed_json(o, "cipherSuitesRaw", row[15]);
  embed_json(o, "curvesRaw", row[16]);
  embed_json(o, "pointFormats", row[17]);
  embed_json(o, "signatureAlgsRaw", row[18]);
  embed_json(o, "supportedVersions", row[19]);
  embed_json(o, "keyShareGroups", row[20]);
  embed_json(o, "pskModes", row[21]);
  embed_json(o, "extensions", row[22]);
  cJSON_AddNumberToObject(o, "isBuiltin", row[23] ? (double)atol(row[23]) : 0);
  cJSON_AddNumberToObject(o, "status", row[24] ? (double)atol(row[24]) : 0);
  cJSON_AddNumberToObject(o, "sort", row[25] ? (double)atol(row[25]) : 0);
  return o;
}

char *db_tls_list_json(long tenant_id) {
  db_lock();
  cJSON *rows = cJSON_CreateArray();
  char sql[1024];
  snprintf(sql, sizeof(sql), "SELECT " SELECT_COLS " FROM biz_tls_fingerprint_profile WHERE tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id) OR (tenant_id=0 AND is_builtin=1) ORDER BY sort ASC, id ASC", tenant_id);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) cJSON_AddItemToArray(rows, row_to_obj(row));
    mysql_free_result(res);
  }
  db_unlock();

  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "rows", rows);
  char *out = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  return out;
}

char *db_tls_one_json(long tenant_id, long id) {
  char sql[1024];
  db_lock();
  snprintf(sql, sizeof(sql), "SELECT " SELECT_COLS " FROM biz_tls_fingerprint_profile WHERE id=%ld AND (tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id) OR (tenant_id=0 AND is_builtin=1)) LIMIT 1", id, tenant_id);
  cJSON *o = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) o = row_to_obj(row);
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

// 把可空字符串字段拼为 SQL 值片段："'esc'"（malloc，调用方 free）或 "NULL"（静态，勿 free）。
// 调用方持锁。返回值用 free_clause 释放。in 为 NULL/空串 → 返回静态 "NULL"
static const char *NULL_CLAUSE = "NULL";
static const char *str_or_null(const char *in) {
  if (!in || !in[0]) return NULL_CLAUSE;
  char *esc = malloc(strlen(in) * 2 + 1);
  if (!esc) return NULL_CLAUSE;
  db_escape(esc, in);
  char *clause = malloc(strlen(esc) + 3);
  if (!clause) { free(esc); return NULL_CLAUSE; }
  snprintf(clause, strlen(esc) + 3, "'%s'", esc);
  free(esc);
  return clause;
}
static void free_clause(const char *c) {
  if (c && c != NULL_CLAUSE) free((void *)c);
}

db_result_t db_tls_create(long tenant_id, const char *name, const char *description, const char *ciphers,
                          const char *ecdh_curve, const char *sigalgs, const char *alpn_json,
                          const char *min_version, const char *max_version, const char *cu_by) {
  long owner_id = tenant_id < 0 ? 0 : tenant_id;
  db_result_t out = { 0 };
  if (!name || !name[0]) { snprintf(out.err, sizeof(out.err), "配置名称不能为空"); return out; }
  char now[32]; utc_now(now, sizeof(now));

  // ciphers 可能较长（cipher 列 text），统一堆分配 SQL 缓冲
  size_t cap = 4096;
  if (ciphers) cap += strlen(ciphers) * 2;
  if (alpn_json) cap += strlen(alpn_json) * 2;
  char *sql = malloc(cap);
  if (!sql) { snprintf(out.err, sizeof(out.err), "内存不足"); return out; }

  db_lock();
  const char *name_v = str_or_null(name);
  const char *desc_v = str_or_null(description);
  const char *cipher_v = str_or_null(ciphers);
  const char *ecdh_v = str_or_null(ecdh_curve);
  const char *sig_v = str_or_null(sigalgs);
  const char *min_v = str_or_null(min_version);
  const char *max_v = str_or_null(max_version);
  const char *alpn_v = str_or_null(alpn_json);
  char *by_esc = db_escape_dup(cu_by ? cu_by : "");
  if (!by_esc) {
    db_unlock();
    free(sql);
    free_clause(name_v); free_clause(desc_v); free_clause(cipher_v); free_clause(ecdh_v);
    free_clause(sig_v); free_clause(min_v); free_clause(max_v); free_clause(alpn_v);
    snprintf(out.err, sizeof(out.err), "内存不足"); return out;
  }

  snprintf(sql, cap,
    "INSERT INTO biz_tls_fingerprint_profile "
    "(tenant_id, name, description, ciphers, ecdh_curve, sigalgs, alpn_protocols, min_version, max_version, "
    "is_builtin, status, sort, create_by, update_by, create_time, update_time) "
    "VALUES (%ld, %s, %s, %s, %s, %s, %s, %s, %s, 0, 1, 0, '%s', '%s', '%s', '%s')",
    owner_id, name_v, desc_v, cipher_v, ecdh_v, sig_v, alpn_v, min_v, max_v, by_esc, by_esc, now, now);
  int aff = exec_sql(sql);
  if (aff >= 0) out.affected = (long)mysql_insert_id(db_conn());
  db_unlock();
  free(sql);
  free(by_esc);
  free_clause(name_v); free_clause(desc_v); free_clause(cipher_v); free_clause(ecdh_v);
  free_clause(sig_v); free_clause(min_v); free_clause(max_v); free_clause(alpn_v);
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "新增失败"); return out; }
  out.ok = true;
  return out;
}

db_result_t db_tls_update(long tenant_id, long id, bool has_name, const char *name,
                          bool has_desc, const char *description,
                          bool has_ciphers, const char *ciphers,
                          bool has_ecdh, const char *ecdh_curve,
                          bool has_sigalgs, const char *sigalgs,
                          bool has_alpn, const char *alpn_json,
                          bool has_min, const char *min_version,
                          bool has_max, const char *max_version,
                          const long *status, const long *sort, const char *update_by) {
  db_result_t out = { 0 };
  char now[32]; utc_now(now, sizeof(now));

  size_t cap = 4096;
  if (ciphers) cap += strlen(ciphers) * 2;
  if (alpn_json) cap += strlen(alpn_json) * 2;
  char *set = malloc(cap);
  if (!set) { snprintf(out.err, sizeof(out.err), "内存不足"); return out; }

  db_lock();
  char check[256];
  snprintf(check, sizeof(check), "SELECT id FROM biz_tls_fingerprint_profile WHERE id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id) AND is_builtin=0 LIMIT 1", id, tenant_id);
  MYSQL_RES *existing = q(check);
  bool owned = existing && mysql_num_rows(existing) > 0;
  if (existing) mysql_free_result(existing);
  if (!owned) { free(set); db_unlock(); snprintf(out.err, sizeof(out.err), "配置不存在或为内置配置"); return out; }
  int off = 0;
  // 每个参与列：取 clause → 拼 SET → free；钳制 off 防超长输入下溢越界
  const char *v;
  if (has_name)    { v = str_or_null(name);        { int _n = snprintf(set + off, cap - off, "name=%s, ", v); if (_n > 0) { off += _n; if (off >= (int)cap) off = (int)cap - 1; } } free_clause(v); }
  if (has_desc)    { v = str_or_null(description); { int _n = snprintf(set + off, cap - off, "description=%s, ", v); if (_n > 0) { off += _n; if (off >= (int)cap) off = (int)cap - 1; } } free_clause(v); }
  if (has_ciphers) { v = str_or_null(ciphers);     { int _n = snprintf(set + off, cap - off, "ciphers=%s, ", v); if (_n > 0) { off += _n; if (off >= (int)cap) off = (int)cap - 1; } } free_clause(v); }
  if (has_ecdh)    { v = str_or_null(ecdh_curve);  { int _n = snprintf(set + off, cap - off, "ecdh_curve=%s, ", v); if (_n > 0) { off += _n; if (off >= (int)cap) off = (int)cap - 1; } } free_clause(v); }
  if (has_sigalgs) { v = str_or_null(sigalgs);     { int _n = snprintf(set + off, cap - off, "sigalgs=%s, ", v); if (_n > 0) { off += _n; if (off >= (int)cap) off = (int)cap - 1; } } free_clause(v); }
  if (has_alpn)    { v = str_or_null(alpn_json);   { int _n = snprintf(set + off, cap - off, "alpn_protocols=%s, ", v); if (_n > 0) { off += _n; if (off >= (int)cap) off = (int)cap - 1; } } free_clause(v); }
  if (has_min)     { v = str_or_null(min_version); { int _n = snprintf(set + off, cap - off, "min_version=%s, ", v); if (_n > 0) { off += _n; if (off >= (int)cap) off = (int)cap - 1; } } free_clause(v); }
  if (has_max)     { v = str_or_null(max_version); { int _n = snprintf(set + off, cap - off, "max_version=%s, ", v); if (_n > 0) { off += _n; if (off >= (int)cap) off = (int)cap - 1; } } free_clause(v); }
  if (status)      { int _n = snprintf(set + off, cap - off, "status=%ld, ", *status); if (_n > 0) { off += _n; if (off >= (int)cap) off = (int)cap - 1; } }
  if (sort)        { int _n = snprintf(set + off, cap - off, "sort=%ld, ", *sort); if (_n > 0) { off += _n; if (off >= (int)cap) off = (int)cap - 1; } }
  char *by_esc = db_escape_dup(update_by ? update_by : "");
  if (!by_esc) { free(set); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
  { int _n = snprintf(set + off, cap - off, "update_by='%s', update_time='%s'", by_esc, now); if (_n > 0) { off += _n; if (off >= (int)cap) off = (int)cap - 1; } }
  free(by_esc);

  char *sql = malloc(cap + 128);
  if (!sql) { free(set); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
  snprintf(sql, cap + 128, "UPDATE biz_tls_fingerprint_profile SET %s WHERE id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id) AND is_builtin=0", set, id, tenant_id);
  int aff = exec_sql(sql);
  db_unlock();
  free(set); free(sql);
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "更新失败"); return out; }
  out.ok = true;
  out.affected = id;
  return out;
}

db_result_t db_tls_delete(long tenant_id, long id) {
  db_result_t out = { 0 };
  char sql[256];
  db_lock();
  // 校验存在（对齐 NestJS remove：不存在抛错）
  snprintf(sql, sizeof(sql), "SELECT id FROM biz_tls_fingerprint_profile WHERE id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id) AND is_builtin=0 LIMIT 1", id, tenant_id);
  bool exists = false;
  MYSQL_RES *res = q(sql);
  if (res) { if (mysql_fetch_row(res)) exists = true; mysql_free_result(res); }
  if (!exists) { db_unlock(); snprintf(out.err, sizeof(out.err), "配置不存在"); return out; }
  snprintf(sql, sizeof(sql), "DELETE FROM biz_tls_fingerprint_profile WHERE id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id) AND is_builtin=0", id, tenant_id);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}
