// 代理池 CRUD 实现（db_proxy.h 声明的落地）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 列名/逻辑逐字对齐 NestJS proxy_pool.service.ts；biz_proxy* 按 tenant_id 隔离，硬删除
// transport_config 为 JSON 列：写入时整段 escape JSON 串，读出时 cJSON_Parse 嵌为对象
//
// Redis 路由态契约（跨后端逐字一致）：写路径落库后 db_proxy_sync_redis() 全量重建
//   HSET qadmin:proxy:configs(field=id,JSON=ProxyStaticConfig) / qadmin:proxy:groups(field=id,JSON=GroupCache)
//   + 重建 qadmin:proxy:group:members:{gid}(Set) + INCR qadmin:proxy:route:version + PUBLISH config-changed
#include "modules_biz/proxy_pool/db_proxy.h"
#include "common/db_internal.h"
#include "common/log.h"
#include "modules_biz/proxy_pool/db_proxy_health.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/env.h"
#include "common/time_util.h"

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
    log_error("db_proxy", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，返回受影响行数；失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_proxy", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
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

// 业务时区时间串(YYYY-MM-DD HH:mm:ss) → UTC 串。解析失败返回 false
// TZ/tzset 是进程级状态，所有模块共用 biz_tz_lock() 避免互相污染
static bool biz_to_utc(const char *biz, char *out, int size) {
  struct tm tmv;
  memset(&tmv, 0, sizeof(tmv));
  if (!strptime(biz, "%Y-%m-%d %H:%M:%S", &tmv)) return false;
  tmv.tm_isdst = -1;
  pthread_mutex_lock(biz_tz_lock());
  char *prev = getenv("TZ");
  char saved[128];
  saved[0] = '\0';
  if (prev) snprintf(saved, sizeof(saved), "%s", prev);
  const char *tz = g_env.biz_timezone;
  if (tz && tz[0]) setenv("TZ", tz, 1); else setenv("TZ", "UTC", 1);
  tzset();
  time_t t = mktime(&tmv);  // 把 tm 当作 biz 时区墙钟解释
  if (saved[0]) setenv("TZ", saved, 1); else setenv("TZ", "UTC", 1);
  tzset();
  pthread_mutex_unlock(biz_tz_lock());
  if (t == (time_t)-1) return false;
  struct tm utc;
  gmtime_r(&t, &utc);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &utc);
  return true;
}

// 拼接 id 列表为 "(1,2,3)"（程序数据，无需转义）
static void build_in(char *buf, int size, const long *ids, int count) {
  int off = snprintf(buf, size, "(");
  for (int i = 0; i < count; i++) off += snprintf(buf + off, size - off, "%s%ld", i ? "," : "", ids[i]);
  snprintf(buf + off, size - off, ")");
}

// transport_config 列值（JSON 串或 NULL）嵌入到 cJSON 对象的 key 上（omitempty：NULL/空对象跳过）
static void embed_transport(cJSON *o, const char *raw) {
  if (!raw || !raw[0]) return;
  cJSON *tc = cJSON_Parse(raw);
  if (tc && cJSON_IsObject(tc) && tc->child) cJSON_AddItemToObject(o, "transportConfig", tc);
  else if (tc) cJSON_Delete(tc);
}

// Call with db_lock held. Foreign references must remain within the owner boundary.
static bool proxy_refs_valid(long tenant_id, const long *backup_id, const char *transport) {
  char sql[384];
  if (backup_id && *backup_id > 0) {
    snprintf(sql, sizeof(sql), "SELECT id FROM biz_proxy WHERE id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id) LIMIT 1", *backup_id, tenant_id);
    MYSQL_RES *res = q(sql);
    bool found = res && mysql_num_rows(res) > 0;
    if (res) mysql_free_result(res);
    if (!found) return false;
  }
  if (!transport || !transport[0]) return true;
  cJSON *tc = cJSON_Parse(transport);
  cJSON *fp = cJSON_GetObjectItem(tc, "tlsFingerprintProfileId");
  long id = cJSON_IsNumber(fp) ? (long)fp->valuedouble :
            (cJSON_IsString(fp) ? atol(fp->valuestring) : 0);
  cJSON_Delete(tc);
  if (id <= 0) return true;
  snprintf(sql, sizeof(sql), "SELECT id FROM biz_tls_fingerprint_profile WHERE id=%ld AND (tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id) OR (tenant_id=0 AND is_builtin=1)) LIMIT 1", id, tenant_id);
  MYSQL_RES *res = q(sql);
  bool found = res && mysql_num_rows(res) > 0;
  if (res) mysql_free_result(res);
  return found;
}

// ========== 代理 CRUD ==========

char *db_proxy_list_json(long tenant_id, const char *name, const char *status, const char *is_healthy,
                         int page_num, int page_size) {
  char where[512];
  int woff = 0;
  db_lock();
  woff += snprintf(where + woff, sizeof(where) - woff, "tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id)", tenant_id);
  if (name && name[0]) {
    char *esc = db_escape_dup(name);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND name LIKE '%%%s%%'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  // status/is_healthy 为数值列：atoi 后以 %d 绑定（杜绝未引号位置的 SQL 注入，对齐 NestJS @IsEnum/@IsNumber）
  if (status && status[0]) {
    int _n = snprintf(where + woff, sizeof(where) - woff, " AND status=%d", atoi(status));
    if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
  }
  if (is_healthy && is_healthy[0]) {
    int _n = snprintf(where + woff, sizeof(where) - woff, " AND is_healthy=%d", atoi(is_healthy));
    if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
  }

  long total = 0;
  char csql[768];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM biz_proxy WHERE %s", where);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  char sql[1100];
  const char *cols =
    "id, name, url, status, is_healthy, last_health_check, health_check_failures, "
    "total_requests, success_requests, avg_latency_ms, base_weight, tier, "
    "soft_concurrency_limit, hard_concurrency_limit, last_capacity_probe, transport_config, "
    "expires_at, fallback_mode, backup_proxy_id, expiry_warn_days, "
    "create_time, update_time, remark";
  if (page_num > 0 || page_size > 0) {
    int pn = page_num > 0 ? page_num : 1;
    int ps = page_size > 0 ? page_size : 10;
    snprintf(sql, sizeof(sql), "SELECT %s FROM biz_proxy WHERE %s ORDER BY id DESC LIMIT %d, %d",
             cols, where, (pn - 1) * ps, ps);
  } else {
    snprintf(sql, sizeof(sql), "SELECT %s FROM biz_proxy WHERE %s ORDER BY id DESC", cols, where);
  }

  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "url", row[2] ? row[2] : "");
      cJSON_AddNumberToObject(o, "status", row[3] ? (double)atol(row[3]) : 0);
      cJSON_AddNumberToObject(o, "isHealthy", row[4] ? (double)atol(row[4]) : 0);
      cJSON_AddStringToObject(o, "lastHealthCheck", row[5] ? row[5] : "");
      cJSON_AddNumberToObject(o, "healthCheckFailures", row[6] ? (double)atol(row[6]) : 0);
      cJSON_AddNumberToObject(o, "totalRequests", row[7] ? (double)atol(row[7]) : 0);
      cJSON_AddNumberToObject(o, "successRequests", row[8] ? (double)atol(row[8]) : 0);
      cJSON_AddNumberToObject(o, "avgLatencyMs", row[9] ? (double)atol(row[9]) : 0);
      cJSON_AddNumberToObject(o, "baseWeight", row[10] ? (double)atol(row[10]) : 0);
      cJSON_AddNumberToObject(o, "tier", row[11] ? (double)atol(row[11]) : 0);
      cJSON_AddNumberToObject(o, "softConcurrencyLimit", row[12] ? (double)atol(row[12]) : 0);
      cJSON_AddNumberToObject(o, "hardConcurrencyLimit", row[13] ? (double)atol(row[13]) : 0);
      cJSON_AddStringToObject(o, "lastCapacityProbe", row[14] ? row[14] : "");
      // transportConfig：DB 是 JSON 串，原样解析为对象（null 时返回 null）
      if (row[15] && row[15][0]) {
        cJSON *tc = cJSON_Parse(row[15]);
        cJSON_AddItemToObject(o, "transportConfig", tc ? tc : cJSON_CreateNull());
      } else {
        cJSON_AddNullToObject(o, "transportConfig");
      }
      cJSON_AddStringToObject(o, "expiresAt", row[16] ? row[16] : "");
      cJSON_AddStringToObject(o, "fallbackMode", row[17] ? row[17] : "none");
      if (row[18]) cJSON_AddNumberToObject(o, "backupProxyId", (double)atol(row[18]));
      else cJSON_AddNullToObject(o, "backupProxyId");
      cJSON_AddNumberToObject(o, "expiryWarnDays", row[19] ? (double)atol(row[19]) : 0);
      cJSON_AddStringToObject(o, "createTime", row[20] ? row[20] : "");
      cJSON_AddStringToObject(o, "updateTime", row[21] ? row[21] : "");
      cJSON_AddStringToObject(o, "remark", row[22] ? row[22] : "");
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

char *db_proxy_one_json(long tenant_id, long id) {
  char sql[1024];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT id, name, url, status, is_healthy, last_health_check, health_check_failures, "
    "total_requests, success_requests, avg_latency_ms, base_weight, tier, "
    "soft_concurrency_limit, hard_concurrency_limit, last_capacity_probe, transport_config, "
    "expires_at, fallback_mode, backup_proxy_id, expiry_warn_days, "
    "create_time, update_time, remark FROM biz_proxy WHERE id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id) LIMIT 1", id, tenant_id);
  cJSON *o = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "url", row[2] ? row[2] : "");
      cJSON_AddNumberToObject(o, "status", row[3] ? (double)atol(row[3]) : 0);
      cJSON_AddNumberToObject(o, "isHealthy", row[4] ? (double)atol(row[4]) : 0);
      cJSON_AddStringToObject(o, "lastHealthCheck", row[5] ? row[5] : "");
      cJSON_AddNumberToObject(o, "healthCheckFailures", row[6] ? (double)atol(row[6]) : 0);
      cJSON_AddNumberToObject(o, "totalRequests", row[7] ? (double)atol(row[7]) : 0);
      cJSON_AddNumberToObject(o, "successRequests", row[8] ? (double)atol(row[8]) : 0);
      cJSON_AddNumberToObject(o, "avgLatencyMs", row[9] ? (double)atol(row[9]) : 0);
      cJSON_AddNumberToObject(o, "baseWeight", row[10] ? (double)atol(row[10]) : 0);
      cJSON_AddNumberToObject(o, "tier", row[11] ? (double)atol(row[11]) : 0);
      cJSON_AddNumberToObject(o, "softConcurrencyLimit", row[12] ? (double)atol(row[12]) : 0);
      cJSON_AddNumberToObject(o, "hardConcurrencyLimit", row[13] ? (double)atol(row[13]) : 0);
      cJSON_AddStringToObject(o, "lastCapacityProbe", row[14] ? row[14] : "");
      if (row[15] && row[15][0]) {
        cJSON *tc = cJSON_Parse(row[15]);
        cJSON_AddItemToObject(o, "transportConfig", tc ? tc : cJSON_CreateNull());
      } else {
        cJSON_AddNullToObject(o, "transportConfig");
      }
      cJSON_AddStringToObject(o, "expiresAt", row[16] ? row[16] : "");
      cJSON_AddStringToObject(o, "fallbackMode", row[17] ? row[17] : "none");
      if (row[18]) cJSON_AddNumberToObject(o, "backupProxyId", (double)atol(row[18]));
      else cJSON_AddNullToObject(o, "backupProxyId");
      cJSON_AddNumberToObject(o, "expiryWarnDays", row[19] ? (double)atol(row[19]) : 0);
      cJSON_AddStringToObject(o, "createTime", row[20] ? row[20] : "");
      cJSON_AddStringToObject(o, "updateTime", row[21] ? row[21] : "");
      cJSON_AddStringToObject(o, "remark", row[22] ? row[22] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

db_result_t db_proxy_create(long tenant_id, const char *name, const char *url, const long *base_weight,
                            const long *tier, const char *transport_config_json,
                            const char *expires_at_biz, const char *fallback_mode,
                            const long *backup_proxy_id, const long *expiry_warn_days,
                            const char *cu_by) {
  long owner_id = tenant_id < 0 ? 0 : tenant_id;
  db_result_t out = { 0 };
  if (!name || !name[0] || !url || !url[0]) {
    snprintf(out.err, sizeof(out.err), "名称和地址不能为空");
    return out;
  }
  char now[32]; utc_now(now, sizeof(now));
  long bw = base_weight ? *base_weight : 30;
  long ti = tier ? *tier : 3;
  long ewd = expiry_warn_days ? *expiry_warn_days : 0;
  bool want_tc = transport_config_json && transport_config_json[0];

  // 转义用户输入（堆缓冲 db_escape_dup，杜绝定长栈溢出）。db_escape_dup 须持锁
  db_lock();
  if (!proxy_refs_valid(tenant_id, backup_proxy_id, transport_config_json)) {
    db_unlock(); snprintf(out.err, sizeof(out.err), "备用代理或 TLS 配置不存在"); return out;
  }
  char *name_esc = db_escape_dup(name);
  char *url_esc = db_escape_dup(url);
  char *fb_esc = db_escape_dup((fallback_mode && fallback_mode[0]) ? fallback_mode : "none");
  char *by_esc = db_escape_dup(cu_by ? cu_by : "");
  char *tc_esc = want_tc ? db_escape_dup(transport_config_json) : NULL;
  db_unlock();
  if (!name_esc || !url_esc || !fb_esc || !by_esc || (want_tc && !tc_esc)) {
    free(name_esc); free(url_esc); free(fb_esc); free(by_esc); free(tc_esc);
    snprintf(out.err, sizeof(out.err), "内存不足");
    return out;
  }

  // expires_at：业务时区串转 UTC，空串=NULL
  char exp_clause[64] = "NULL";
  if (expires_at_biz && expires_at_biz[0]) {
    char exp_utc[32];
    if (!biz_to_utc(expires_at_biz, exp_utc, sizeof(exp_utc))) {
      free(name_esc); free(url_esc); free(fb_esc); free(by_esc); free(tc_esc);
      snprintf(out.err, sizeof(out.err), "到期时间格式错误");
      return out;
    }
    snprintf(exp_clause, sizeof(exp_clause), "'%s'", exp_utc);
  }

  char backup_clause[32] = "NULL";
  if (backup_proxy_id && *backup_proxy_id > 0)
    snprintf(backup_clause, sizeof(backup_clause), "%ld", *backup_proxy_id);

  size_t sqlsize = strlen(name_esc) + strlen(url_esc) + strlen(fb_esc) + strlen(by_esc) +
                   (tc_esc ? strlen(tc_esc) : 0) + 512;
  char *sql = malloc(sqlsize);
  if (!sql) {
    free(name_esc); free(url_esc); free(fb_esc); free(by_esc); free(tc_esc);
    snprintf(out.err, sizeof(out.err), "内存不足");
    return out;
  }
  snprintf(sql, sqlsize,
    "INSERT INTO biz_proxy (tenant_id, name, url, base_weight, tier, transport_config, expires_at, "
    "fallback_mode, backup_proxy_id, expiry_warn_days, create_by, update_by, create_time, update_time) "
    "VALUES (%ld, '%s', '%s', %ld, %ld, %s%s%s, %s, '%s', %s, %ld, '%s', '%s', '%s', '%s')",
    owner_id, name_esc, url_esc, bw, ti,
    tc_esc ? "'" : "", tc_esc ? tc_esc : "NULL", tc_esc ? "'" : "",
    exp_clause, fb_esc, backup_clause, ewd, by_esc, by_esc, now, now);

  db_lock();
  int aff = exec_sql(sql);
  if (aff >= 0) out.affected = (long)mysql_insert_id(db_conn());
  db_unlock();
  free(name_esc); free(url_esc); free(fb_esc); free(by_esc); free(tc_esc); free(sql);
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "新增失败"); return out; }
  out.ok = true;
  return out;
}

db_result_t db_proxy_update(long tenant_id, long id, const char *name, const char *url, const long *status,
                            const long *base_weight, const long *tier,
                            bool has_transport, const char *transport_config_json,
                            bool has_expires, const char *expires_at_biz,
                            const char *fallback_mode, bool has_backup, const long *backup_proxy_id,
                            const long *expiry_warn_days, const char *update_by) {
  db_result_t out = { 0 };
  db_lock();
  char chk[256];
  snprintf(chk, sizeof(chk), "SELECT id FROM biz_proxy WHERE id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id) LIMIT 1", id, tenant_id);
  MYSQL_RES *cres = q(chk);
  bool found = false;
  if (cres) { if (mysql_fetch_row(cres)) found = true; mysql_free_result(cres); }
  if (!found) { db_unlock(); snprintf(out.err, sizeof(out.err), "代理不存在"); return out; }
  if ((backup_proxy_id && *backup_proxy_id == id) ||
      !proxy_refs_valid(tenant_id, has_backup ? backup_proxy_id : NULL, has_transport ? transport_config_json : NULL)) {
    db_unlock(); snprintf(out.err, sizeof(out.err), "备用代理或 TLS 配置无效"); return out;
  }

  char now[32]; utc_now(now, sizeof(now));
  // SET 子句动态拼（transport_config 可能很大）
  size_t setsize = 16384;
  char *set = malloc(setsize);
  if (!set) { db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
  int off = 0;
  if (name) {
    char *esc = db_escape_dup(name);
    if (!esc) { free(set); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
    off += snprintf(set + off, setsize - off, "name='%s', ", esc);
    free(esc);
  }
  if (url) {
    char *esc = db_escape_dup(url);
    if (!esc) { free(set); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
    off += snprintf(set + off, setsize - off, "url='%s', ", esc);
    free(esc);
  }
  if (status) off += snprintf(set + off, setsize - off, "status=%ld, ", *status);
  if (base_weight) off += snprintf(set + off, setsize - off, "base_weight=%ld, ", *base_weight);
  if (tier) off += snprintf(set + off, setsize - off, "tier=%ld, ", *tier);
  if (has_transport) {
    if (transport_config_json && transport_config_json[0]) {
      char *tc_esc = db_escape_dup(transport_config_json);
      if (!tc_esc) { free(set); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
      off += snprintf(set + off, setsize - off, "transport_config='%s', ", tc_esc);
      free(tc_esc);
    } else {
      off += snprintf(set + off, setsize - off, "transport_config=NULL, ");
    }
  }
  if (has_expires) {
    if (expires_at_biz && expires_at_biz[0]) {
      char exp_utc[32];
      if (!biz_to_utc(expires_at_biz, exp_utc, sizeof(exp_utc))) {
        free(set); db_unlock(); snprintf(out.err, sizeof(out.err), "到期时间格式错误"); return out;
      }
      off += snprintf(set + off, setsize - off, "expires_at='%s', ", exp_utc);
    } else {
      off += snprintf(set + off, setsize - off, "expires_at=NULL, ");
    }
  }
  if (fallback_mode) {
    char *esc = db_escape_dup(fallback_mode);
    if (!esc) { free(set); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
    off += snprintf(set + off, setsize - off, "fallback_mode='%s', ", esc);
    free(esc);
  }
  if (has_backup) {
    if (backup_proxy_id && *backup_proxy_id > 0)
      off += snprintf(set + off, setsize - off, "backup_proxy_id=%ld, ", *backup_proxy_id);
    else
      off += snprintf(set + off, setsize - off, "backup_proxy_id=NULL, ");
  }
  if (expiry_warn_days) off += snprintf(set + off, setsize - off, "expiry_warn_days=%ld, ", *expiry_warn_days);
  char *by_esc = db_escape_dup(update_by ? update_by : "");
  if (!by_esc) { free(set); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
  off += snprintf(set + off, setsize - off, "update_by='%s', update_time='%s'", by_esc, now);
  free(by_esc);

  size_t sqlsize = setsize + 128;
  char *sql = malloc(sqlsize);
  if (!sql) { free(set); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
  snprintf(sql, sqlsize, "UPDATE biz_proxy SET %s WHERE id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id)", set, id, tenant_id);
  int aff = exec_sql(sql);
  db_unlock();
  free(set); free(sql);
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "更新失败"); return out; }
  out.ok = true;
  out.affected = id;
  return out;
}

db_result_t db_proxy_delete(long tenant_id, long id) {
  db_result_t out = { 0 };
  char sql[256];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM biz_proxy_group_rel WHERE proxy_id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id)", id, tenant_id);
  exec_sql(sql);
  snprintf(sql, sizeof(sql), "DELETE FROM biz_proxy WHERE id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id)", id, tenant_id);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

db_result_t db_proxy_delete_many(long tenant_id, const long *ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  build_in(in, sizeof(in), ids, count);
  char sql[4400];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM biz_proxy_group_rel WHERE proxy_id IN %s AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id)", in, tenant_id);
  exec_sql(sql);
  snprintf(sql, sizeof(sql), "DELETE FROM biz_proxy WHERE id IN %s AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id)", in, tenant_id);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "批量删除失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

db_result_t db_proxy_create_many(long tenant_id, const char *const *names, const char *const *urls,
                                 int count, long *out_ids) {
  long owner_id = tenant_id < 0 ? 0 : tenant_id;
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char now[32]; utc_now(now, sizeof(now));

  // 先全部转义并按实际转义后长度求和分配 vals 缓冲（杜绝定长估算下的堆溢出；name/url 无 @MaxLength 可超长）
  db_lock();
  char **names_esc = calloc(count, sizeof(char *));
  char **urls_esc = calloc(count, sizeof(char *));
  if (!names_esc || !urls_esc) {
    free(names_esc); free(urls_esc); db_unlock();
    snprintf(out.err, sizeof(out.err), "内存不足"); return out;
  }
  size_t cap = 256;
  bool esc_ok = true;
  for (int i = 0; i < count; i++) {
    names_esc[i] = db_escape_dup(names[i] ? names[i] : "");
    urls_esc[i] = db_escape_dup(urls[i] ? urls[i] : "");
    if (!names_esc[i] || !urls_esc[i]) { esc_ok = false; break; }
    // 每项: ("name","url","now","now"), + 标点/引号约 32 字节余量
    cap += strlen(names_esc[i]) + strlen(urls_esc[i]) + strlen(now) * 2 + 64;
  }
  char *vals = esc_ok ? malloc(cap) : NULL;
  if (!vals) {
    for (int i = 0; i < count; i++) { free(names_esc[i]); free(urls_esc[i]); }
    free(names_esc); free(urls_esc); db_unlock();
    snprintf(out.err, sizeof(out.err), "内存不足"); return out;
  }
  int voff = 0;
  for (int i = 0; i < count; i++) {
    int n = snprintf(vals + voff, cap - voff, "%s(%ld, '%s', '%s', '%s', '%s')",
                     i ? "," : "", owner_id, names_esc[i], urls_esc[i], now, now);
    if (n > 0) voff += n;
    free(names_esc[i]); free(urls_esc[i]);
  }
  free(names_esc); free(urls_esc);

  size_t sqlsize = cap + 256;
  char *sql = malloc(sqlsize);
  if (!sql) { db_unlock(); free(vals); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
  snprintf(sql, sqlsize,
    "INSERT INTO biz_proxy (tenant_id, name, url, create_time, update_time) VALUES %s", vals);
  int aff = exec_sql(sql);
  long first_id = (aff > 0) ? (long)mysql_insert_id(db_conn()) : 0;
  db_unlock();
  free(vals); free(sql);
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "批量新增失败"); return out; }
  // 批量 INSERT 后 mysql_insert_id 返回首行主键，后续行自增连续（默认 innodb_autoinc_lock_mode）
  for (int i = 0; i < count; i++) out_ids[i] = first_id + i;
  out.ok = true;
  out.affected = aff;
  return out;
}

char *db_proxy_group_list_json(long tenant_id) {
  db_lock();
  cJSON *rows = cJSON_CreateArray();
  char sql[512];
  snprintf(sql, sizeof(sql),
    "SELECT id, name, description, status, sort, transport_config, create_time, update_time, remark "
    "FROM biz_proxy_group WHERE tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id) ORDER BY sort ASC, id ASC", tenant_id);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "description", row[2] ? row[2] : "");
      cJSON_AddNumberToObject(o, "status", row[3] ? (double)atol(row[3]) : 0);
      cJSON_AddNumberToObject(o, "sort", row[4] ? (double)atol(row[4]) : 0);
      if (row[5] && row[5][0]) {
        cJSON *tc = cJSON_Parse(row[5]);
        cJSON_AddItemToObject(o, "transportConfig", tc ? tc : cJSON_CreateNull());
      } else {
        cJSON_AddNullToObject(o, "transportConfig");
      }
      cJSON_AddStringToObject(o, "createTime", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "updateTime", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "remark", row[8] ? row[8] : "");
      cJSON_AddItemToArray(rows, o);
    }
    mysql_free_result(res);
  }
  db_unlock();
  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "rows", rows);
  char *out = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  return out;
}

db_result_t db_proxy_group_create(long tenant_id, const char *name, const char *description, const long *status,
                                  const long *sort, const char *transport_config_json,
                                  const char *cu_by) {
  long owner_id = tenant_id < 0 ? 0 : tenant_id;
  db_result_t out = { 0 };
  if (!name || !name[0]) { snprintf(out.err, sizeof(out.err), "分组名称不能为空"); return out; }
  char now[32]; utc_now(now, sizeof(now));
  long st = status ? *status : 1;
  long so = sort ? *sort : 0;
  bool want_desc = description && description[0];
  bool want_tc = transport_config_json && transport_config_json[0];

  db_lock();
  if (!proxy_refs_valid(tenant_id, NULL, transport_config_json)) {
    db_unlock(); snprintf(out.err, sizeof(out.err), "TLS 配置不存在"); return out;
  }
  char *name_esc = db_escape_dup(name);
  char *by_esc = db_escape_dup(cu_by ? cu_by : "");
  char *desc_esc = want_desc ? db_escape_dup(description) : NULL;
  char *tc_esc = want_tc ? db_escape_dup(transport_config_json) : NULL;
  if (!name_esc || !by_esc || (want_desc && !desc_esc) || (want_tc && !tc_esc)) {
    free(name_esc); free(by_esc); free(desc_esc); free(tc_esc);
    db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out;
  }
  size_t sqlsize = strlen(name_esc) + strlen(by_esc) +
                   (desc_esc ? strlen(desc_esc) : 0) + (tc_esc ? strlen(tc_esc) : 0) + 512;
  char *sql = malloc(sqlsize);
  if (!sql) {
    free(name_esc); free(by_esc); free(desc_esc); free(tc_esc);
    db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out;
  }
  snprintf(sql, sqlsize,
    "INSERT INTO biz_proxy_group (tenant_id, name, description, status, sort, transport_config, "
    "create_by, update_by, create_time, update_time) "
    "VALUES (%ld, '%s', %s%s%s, %ld, %ld, %s%s%s, '%s', '%s', '%s', '%s')",
    owner_id, name_esc,
    desc_esc ? "'" : "", desc_esc ? desc_esc : "NULL", desc_esc ? "'" : "",
    st, so,
    tc_esc ? "'" : "", tc_esc ? tc_esc : "NULL", tc_esc ? "'" : "",
    by_esc, by_esc, now, now);
  int aff = exec_sql(sql);
  if (aff >= 0) out.affected = (long)mysql_insert_id(db_conn());
  db_unlock();
  free(name_esc); free(by_esc); free(desc_esc); free(tc_esc); free(sql);
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "新增失败"); return out; }
  out.ok = true;
  return out;
}

db_result_t db_proxy_group_update(long tenant_id, long id, const char *name, const char *description,
                                  const long *status, const long *sort,
                                  bool has_transport, const char *transport_config_json,
                                  const char *update_by) {
  db_result_t out = { 0 };
  db_lock();
  char chk[256];
  snprintf(chk, sizeof(chk), "SELECT id FROM biz_proxy_group WHERE id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id) LIMIT 1", id, tenant_id);
  MYSQL_RES *cres = q(chk);
  bool found = false;
  if (cres) { if (mysql_fetch_row(cres)) found = true; mysql_free_result(cres); }
  if (!found) { db_unlock(); snprintf(out.err, sizeof(out.err), "分组不存在"); return out; }
  if (has_transport && !proxy_refs_valid(tenant_id, NULL, transport_config_json)) {
    db_unlock(); snprintf(out.err, sizeof(out.err), "TLS 配置不存在"); return out;
  }

  char now[32]; utc_now(now, sizeof(now));
  size_t setsize = 16384;
  char *set = malloc(setsize);
  if (!set) { db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
  int off = 0;
  if (name) {
    char *esc = db_escape_dup(name);
    if (!esc) { free(set); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
    off += snprintf(set + off, setsize - off, "name='%s', ", esc);
    free(esc);
  }
  if (description) {
    char *esc = db_escape_dup(description);
    if (!esc) { free(set); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
    off += snprintf(set + off, setsize - off, "description='%s', ", esc);
    free(esc);
  }
  if (status) off += snprintf(set + off, setsize - off, "status=%ld, ", *status);
  if (sort) off += snprintf(set + off, setsize - off, "sort=%ld, ", *sort);
  if (has_transport) {
    if (transport_config_json && transport_config_json[0]) {
      char *tc_esc = db_escape_dup(transport_config_json);
      if (!tc_esc) { free(set); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
      off += snprintf(set + off, setsize - off, "transport_config='%s', ", tc_esc);
      free(tc_esc);
    } else {
      off += snprintf(set + off, setsize - off, "transport_config=NULL, ");
    }
  }
  char *by_esc = db_escape_dup(update_by ? update_by : "");
  if (!by_esc) { free(set); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
  off += snprintf(set + off, setsize - off, "update_by='%s', update_time='%s'", by_esc, now);
  free(by_esc);

  size_t sqlsize = setsize + 128;
  char *sql = malloc(sqlsize);
  if (!sql) { free(set); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
  snprintf(sql, sqlsize, "UPDATE biz_proxy_group SET %s WHERE id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id)", set, id, tenant_id);
  int aff = exec_sql(sql);
  db_unlock();
  free(set); free(sql);
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "更新失败"); return out; }
  out.ok = true;
  out.affected = id;
  return out;
}

db_result_t db_proxy_group_delete(long tenant_id, long id) {
  db_result_t out = { 0 };
  char sql[256];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM biz_proxy_group_rel WHERE group_id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id)", id, tenant_id);
  exec_sql(sql);
  snprintf(sql, sizeof(sql), "DELETE FROM biz_proxy_group WHERE id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id)", id, tenant_id);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

// ========== 代理-分组关联 ==========

char *db_proxy_group_ids_json(long tenant_id, long proxy_id) {
  char sql[256];
  db_lock();
  snprintf(sql, sizeof(sql), "SELECT group_id FROM biz_proxy_group_rel WHERE proxy_id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id)", proxy_id, tenant_id);
  cJSON *arr = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL)
      if (row[0]) cJSON_AddItemToArray(arr, cJSON_CreateNumber((double)atol(row[0])));
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

char *db_proxy_groups_batch_json(long tenant_id, const long *proxy_ids, int count) {
  cJSON *map = cJSON_CreateObject();
  if (count <= 0) { char *o = cJSON_PrintUnformatted(map); cJSON_Delete(map); return o; }
  char in[4096];
  build_in(in, sizeof(in), proxy_ids, count);
  char sql[4400];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT proxy_id, group_id FROM biz_proxy_group_rel WHERE proxy_id IN %s AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id)", in, tenant_id);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      if (!row[0] || !row[1]) continue;
      cJSON *arr = cJSON_GetObjectItem(map, row[0]);
      if (!arr) { arr = cJSON_CreateArray(); cJSON_AddItemToObject(map, row[0], arr); }
      cJSON_AddItemToArray(arr, cJSON_CreateNumber((double)atol(row[1])));
    }
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(map);
  cJSON_Delete(map);
  return out;
}

db_result_t db_proxy_set_groups(long tenant_id, long proxy_id, const long *group_ids, int count) {
  db_result_t out = { 0 };
  db_lock();
  // 锁内校验代理存在
  char chk[256];
  snprintf(chk, sizeof(chk), "SELECT id,tenant_id FROM biz_proxy WHERE id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id) LIMIT 1", proxy_id, tenant_id);
  MYSQL_RES *pres = q(chk);
  bool pexists = false;
  long owner_id = 0;
  if (pres) {
    MYSQL_ROW r = mysql_fetch_row(pres);
    if (r) { pexists = true; owner_id = r[1] ? atol(r[1]) : 0; }
    mysql_free_result(pres);
  }
  if (!pexists) { db_unlock(); snprintf(out.err, sizeof(out.err), "代理 %ld 不存在", proxy_id); return out; }

  // 校验目标分组存在
  if (count > 0) {
    char in[4096];
    build_in(in, sizeof(in), group_ids, count);
    char gsql[4200];
    snprintf(gsql, sizeof(gsql), "SELECT COUNT(DISTINCT id) FROM biz_proxy_group WHERE id IN %s AND tenant_id=%ld", in, owner_id);
    long found_groups = 0;
    MYSQL_RES *gres = q(gsql);
    if (gres) { MYSQL_ROW r = mysql_fetch_row(gres); if (r && r[0]) found_groups = atol(r[0]); mysql_free_result(gres); }
    // 去重后的目标数（count 可能含重复，DB DISTINCT 已去重；用 set 数比对）
    // 简化：要求 found_groups == 去重 id 数
    long uniq = 0;
    for (int i = 0; i < count; i++) {
      bool dup = false;
      for (int j = 0; j < i; j++) if (group_ids[j] == group_ids[i]) { dup = true; break; }
      if (!dup) uniq++;
    }
    if (found_groups != uniq) { db_unlock(); snprintf(out.err, sizeof(out.err), "部分分组不存在"); return out; }
  }

  // delete + insert
  char dsql[256];
  snprintf(dsql, sizeof(dsql), "DELETE FROM biz_proxy_group_rel WHERE proxy_id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id)", proxy_id, tenant_id);
  if (exec_sql(dsql) < 0) { db_unlock(); snprintf(out.err, sizeof(out.err), "设置失败"); return out; }

  if (count > 0) {
    char now[32]; utc_now(now, sizeof(now));
    // 批量 INSERT（去重）
    char vals[32768];
    int voff = 0;
    int written = 0;
    for (int i = 0; i < count; i++) {
      bool dup = false;
      for (int j = 0; j < i; j++) if (group_ids[j] == group_ids[i]) { dup = true; break; }
      if (dup) continue;
      voff += snprintf(vals + voff, sizeof(vals) - voff, "%s(%ld, %ld, %ld, '%s', '%s')",
                       written ? "," : "", owner_id, proxy_id, group_ids[i], now, now);
      written++;
    }
    if (written > 0) {
      char isql[33000];
      snprintf(isql, sizeof(isql),
        "INSERT INTO biz_proxy_group_rel (tenant_id, proxy_id, group_id, create_time, update_time) VALUES %s", vals);
      if (exec_sql(isql) < 0) { db_unlock(); snprintf(out.err, sizeof(out.err), "设置失败"); return out; }
    }
  }
  db_unlock();
  out.ok = true;
  return out;
}

// ========== 传输层配置 ==========

// 取 biz_proxy_config config_json，配置缺失返回 def（已 strdup）
static char *config_json_get(long tenant_id, const char *config_key, const char *def) {
  if (tenant_id < 0) tenant_id = 0;
  char key_esc[128]; char sql[256];
  db_lock();
  db_escape(key_esc, config_key);
  snprintf(sql, sizeof(sql), "SELECT config_json FROM biz_proxy_config WHERE tenant_id=%ld AND config_key='%s' LIMIT 1", tenant_id, key_esc);
  char *out = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0] && row[0][0]) out = strdup(row[0]);
    mysql_free_result(res);
  }
  db_unlock();
  return out ? out : strdup(def);
}

// upsert biz_proxy_config config_json（config_key 唯一）
static db_result_t config_json_upsert(long tenant_id, const char *config_key, const char *description,
                                      const char *config_json) {
  if (tenant_id < 0) tenant_id = 0;
  db_result_t out = { 0 };
  char now[32]; utc_now(now, sizeof(now));
  size_t jlen = config_json ? strlen(config_json) : 0;
  char *j_esc = malloc(jlen * 2 + 1);
  if (!j_esc) { snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
  char key_esc[128], desc_esc[256];
  db_lock();
  db_escape(j_esc, config_json ? config_json : "");
  db_escape(key_esc, config_key);
  db_escape(desc_esc, description ? description : "");

  char chk[256];
  snprintf(chk, sizeof(chk), "SELECT id FROM biz_proxy_config WHERE tenant_id=%ld AND config_key='%s' LIMIT 1", tenant_id, key_esc);
  long row_id = 0;
  MYSQL_RES *cres = q(chk);
  if (cres) { MYSQL_ROW r = mysql_fetch_row(cres); if (r && r[0]) row_id = atol(r[0]); mysql_free_result(cres); }

  size_t sqlsize = jlen * 2 + 1024;
  char *sql = malloc(sqlsize);
  if (!sql) { free(j_esc); db_unlock(); snprintf(out.err, sizeof(out.err), "内存不足"); return out; }
  if (row_id > 0) {
    snprintf(sql, sqlsize,
      "UPDATE biz_proxy_config SET config_json='%s', update_time='%s' WHERE id=%ld AND tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id)", j_esc, now, row_id, tenant_id);
  } else {
    snprintf(sql, sqlsize,
      "INSERT INTO biz_proxy_config (tenant_id, config_key, config_value, description, config_json, create_time, update_time) "
      "VALUES (%ld, '%s', '', '%s', '%s', '%s', '%s')", tenant_id, key_esc, desc_esc, j_esc, now, now);
  }
  int aff = exec_sql(sql);
  db_unlock();
  free(j_esc); free(sql);
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "保存失败"); return out; }
  out.ok = true;
  return out;
}

char *db_proxy_transport_config_json(long tenant_id) {
  return config_json_get(tenant_id, "transport", "{}");
}

db_result_t db_proxy_transport_config_update(long tenant_id, const char *config_json) {
  db_lock();
  bool valid = proxy_refs_valid(tenant_id, NULL, config_json);
  db_unlock();
  if (!valid) {
    db_result_t out = {0};
    snprintf(out.err, sizeof(out.err), "TLS 配置不存在");
    return out;
  }
  return config_json_upsert(tenant_id, "transport", "传输层配置", config_json && config_json[0] ? config_json : "{}");
}

// ========== init ==========

char *db_proxy_init_json(long tenant_id) {
  char *proxies = db_proxy_list_json(tenant_id, NULL, NULL, NULL, 0, 0);   // 全部
  char *groups = db_proxy_group_list_json(tenant_id);
  char *transport = db_proxy_transport_config_json(tenant_id);
  // healthCheckConfig 与 db_proxy_health 模块默认语义一致（行缺失 cronEnabled=true）
  bool cron_enabled = db_proxy_health_get_cron_enabled(tenant_id);

  // proxyGroups: 全部关联聚合
  cJSON *proxy_groups = cJSON_CreateObject();
  db_lock();
  char sql[256];
  snprintf(sql, sizeof(sql), "SELECT proxy_id, group_id FROM biz_proxy_group_rel WHERE tenant_id=COALESCE(NULLIF(%ld,-1),tenant_id)", tenant_id);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      if (!row[0] || !row[1]) continue;
      cJSON *arr = cJSON_GetObjectItem(proxy_groups, row[0]);
      if (!arr) { arr = cJSON_CreateArray(); cJSON_AddItemToObject(proxy_groups, row[0], arr); }
      cJSON_AddItemToArray(arr, cJSON_CreateNumber((double)atol(row[1])));
    }
    mysql_free_result(res);
  }
  db_unlock();

  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "proxies", proxies ? cJSON_Parse(proxies) : cJSON_CreateObject());
  cJSON_AddItemToObject(data, "groups", groups ? cJSON_Parse(groups) : cJSON_CreateObject());
  cJSON_AddItemToObject(data, "proxyGroups", proxy_groups);
  cJSON *hc = cJSON_CreateObject();
  cJSON_AddBoolToObject(hc, "cronEnabled", cron_enabled);
  cJSON_AddItemToObject(data, "healthCheckConfig", hc);
  cJSON_AddItemToObject(data, "transportConfig", transport ? cJSON_Parse(transport) : cJSON_CreateObject());
  free(proxies); free(groups); free(transport);
  char *out = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  return out;
}

// ========== Redis 路由态全量重建 ==========

// 构建单代理 ProxyStaticConfig JSON（对齐 NestJS buildStaticConfig；含到期回退字段）。调用方 free
static char *build_static_config_json(MYSQL_ROW row, const int *group_ids, int gcount) {
  // row 列顺序见 db_proxy_sync_redis 的 SELECT
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "id", row[0] ? (double)atol(row[0]) : 0);
  cJSON_AddNumberToObject(o, "tenantId", row[14] ? (double)atol(row[14]) : 0);
  cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
  cJSON_AddStringToObject(o, "url", row[2] ? row[2] : "");
  cJSON_AddNumberToObject(o, "status", row[3] ? (double)atol(row[3]) : 0);
  cJSON_AddBoolToObject(o, "isHealthy", row[4] && atol(row[4]) == 1);
  cJSON_AddNumberToObject(o, "baseWeight", row[5] ? (double)atol(row[5]) : 30);
  cJSON_AddNumberToObject(o, "tier", row[6] ? (double)atol(row[6]) : 3);
  cJSON *gids = cJSON_CreateArray();
  for (int i = 0; i < gcount; i++) cJSON_AddItemToArray(gids, cJSON_CreateNumber(group_ids[i]));
  cJSON_AddItemToObject(o, "groupIds", gids);
  cJSON_AddNumberToObject(o, "softConcurrencyLimit", row[7] ? (double)atol(row[7]) : 0);
  cJSON_AddNumberToObject(o, "hardConcurrencyLimit", row[8] ? (double)atol(row[8]) : 0);
  embed_transport(o, row[9]);  // transportConfig（omitempty）
  // 到期回退（对齐 NestJS：expiresAtMs epoch ms / fallbackMode / backupProxyId / expiryWarnDays）
  if (row[10] && row[10][0]) {
    struct tm tmv; memset(&tmv, 0, sizeof(tmv));
    if (strptime(row[10], "%Y-%m-%d %H:%M:%S", &tmv)) {
      time_t t = timegm(&tmv);  // DB 存 UTC
      cJSON_AddNumberToObject(o, "expiresAtMs", (double)t * 1000.0);
    }
  }
  cJSON_AddStringToObject(o, "fallbackMode", row[11] ? row[11] : "none");
  if (row[12]) cJSON_AddNumberToObject(o, "backupProxyId", (double)atol(row[12]));
  cJSON_AddNumberToObject(o, "expiryWarnDays", row[13] ? (double)atol(row[13]) : 0);
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

void db_proxy_sync_redis(void) {
  // 1) 读全部关联 → proxyId → groupIds 映射（最多够用即可，简单数组）
  // 用 cJSON 临时对象做映射（key=proxyId 字符串 → 数组）
  cJSON *rel_map = cJSON_CreateObject();
  db_lock();
  MYSQL_RES *rrel = q("SELECT r.proxy_id, r.group_id FROM biz_proxy_group_rel r JOIN biz_proxy p ON p.id=r.proxy_id AND p.tenant_id=r.tenant_id JOIN biz_proxy_group g ON g.id=r.group_id AND g.tenant_id=r.tenant_id");
  if (rrel) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(rrel)) != NULL) {
      if (!row[0] || !row[1]) continue;
      cJSON *arr = cJSON_GetObjectItem(rel_map, row[0]);
      if (!arr) { arr = cJSON_CreateArray(); cJSON_AddItemToObject(rel_map, row[0], arr); }
      cJSON_AddItemToArray(arr, cJSON_CreateNumber((double)atol(row[1])));
    }
    mysql_free_result(rrel);
  }

  // 2) 读全部代理，逐个 HSET configs；记录现存 id 集合
  cJSON *live_proxy_ids = cJSON_CreateArray();
  MYSQL_RES *res = q(
    "SELECT id, name, url, status, is_healthy, base_weight, tier, "
    "soft_concurrency_limit, hard_concurrency_limit, transport_config, "
    "expires_at, fallback_mode, backup_proxy_id, expiry_warn_days, tenant_id FROM biz_proxy");
  // 收集到内存再写 Redis（Redis 调用不持 db_lock，避免与 db 锁交叉）
  typedef struct { char *id; char *json; } cfg_entry_t;
  cfg_entry_t *cfgs = NULL; int ccount = 0, ccap = 0;
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      if (!row[0]) continue;
      int gids[256]; int gn = 0;
      cJSON *arr = cJSON_GetObjectItem(rel_map, row[0]);
      if (arr) {
        cJSON *it = NULL;
        cJSON_ArrayForEach(it, arr) { if (gn < 256 && cJSON_IsNumber(it)) gids[gn++] = it->valueint; }
      }
      char *json = build_static_config_json(row, gids, gn);
      if (ccount >= ccap) { ccap = ccap ? ccap * 2 : 16; cfgs = realloc(cfgs, sizeof(cfg_entry_t) * ccap); }
      cfgs[ccount].id = strdup(row[0]);
      cfgs[ccount].json = json;
      ccount++;
      cJSON_AddItemToArray(live_proxy_ids, cJSON_CreateString(row[0]));
    }
    mysql_free_result(res);
  }

  // 3) 读全部分组 → group cache JSON + 现存 id 集合
  typedef struct { char *id; char *json; } grp_entry_t;
  grp_entry_t *grps = NULL; int gcount = 0, gcap = 0;
  cJSON *live_group_ids = cJSON_CreateArray();
  MYSQL_RES *gres = q("SELECT id, name, status, transport_config, tenant_id FROM biz_proxy_group");
  if (gres) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(gres)) != NULL) {
      if (!row[0]) continue;
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", (double)atol(row[0]));
      cJSON_AddStringToObject(o, "name", row[1] ? row[1] : "");
      cJSON_AddNumberToObject(o, "status", row[2] ? (double)atol(row[2]) : 0);
      cJSON_AddNumberToObject(o, "tenantId", row[4] ? (double)atol(row[4]) : 0);
      embed_transport(o, row[3]);
      char *json = cJSON_PrintUnformatted(o);
      cJSON_Delete(o);
      if (gcount >= gcap) { gcap = gcap ? gcap * 2 : 16; grps = realloc(grps, sizeof(grp_entry_t) * gcap); }
      grps[gcount].id = strdup(row[0]);
      grps[gcount].json = json;
      gcount++;
      cJSON_AddItemToArray(live_group_ids, cJSON_CreateString(row[0]));
    }
    mysql_free_result(gres);
  }

  // 4) group members：gid → [proxyId...]（从 rel_map 反向）
  // 直接重读关联表按 group 聚合
  cJSON *member_map = cJSON_CreateObject();  // gid 字符串 → [proxyId 字符串...]
  MYSQL_RES *mres = q("SELECT r.group_id, r.proxy_id FROM biz_proxy_group_rel r JOIN biz_proxy p ON p.id=r.proxy_id AND p.tenant_id=r.tenant_id JOIN biz_proxy_group g ON g.id=r.group_id AND g.tenant_id=r.tenant_id");
  if (mres) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(mres)) != NULL) {
      if (!row[0] || !row[1]) continue;
      cJSON *arr = cJSON_GetObjectItem(member_map, row[0]);
      if (!arr) { arr = cJSON_CreateArray(); cJSON_AddItemToObject(member_map, row[0], arr); }
      cJSON_AddItemToArray(arr, cJSON_CreateString(row[1]));
    }
    mysql_free_result(mres);
  }
  db_unlock();

  // ===== 以下写 Redis（不持 db_lock）=====

  // 5) HSET configs + 删除 DB 已不存在的 stale field
  int ncount = 0;
  char **existing = redis_hgetall(RK_PROXY_CONFIGS, &ncount);  // [field,val,...]
  for (int i = 0; i < ncount; i += 2) {
    bool live = false;
    cJSON *it = NULL;
    cJSON_ArrayForEach(it, live_proxy_ids) { if (strcmp(it->valuestring, existing[i]) == 0) { live = true; break; } }
    if (!live) redis_hdel(RK_PROXY_CONFIGS, existing[i]);
  }
  if (existing) redis_free_array(existing, ncount);
  for (int i = 0; i < ccount; i++) redis_hset(RK_PROXY_CONFIGS, cfgs[i].id, cfgs[i].json);

  // 6) HSET groups + 删除 stale
  int ngcount = 0;
  char **gexisting = redis_hgetall(RK_PROXY_GROUPS, &ngcount);
  for (int i = 0; i < ngcount; i += 2) {
    bool live = false;
    cJSON *it = NULL;
    cJSON_ArrayForEach(it, live_group_ids) { if (strcmp(it->valuestring, gexisting[i]) == 0) { live = true; break; } }
    if (!live) {
      redis_hdel(RK_PROXY_GROUPS, gexisting[i]);
      char mk[128]; rk_proxy_group_members(mk, sizeof(mk), atol(gexisting[i]));
      redis_del(mk);
    }
  }
  if (gexisting) redis_free_array(gexisting, ngcount);
  for (int i = 0; i < gcount; i++) redis_hset(RK_PROXY_GROUPS, grps[i].id, grps[i].json);

  // 7) 重建 group:members:{gid}（DEL 后逐个 SADD，确保与 DB 一致）
  for (int i = 0; i < gcount; i++) {
    char mk[128]; rk_proxy_group_members(mk, sizeof(mk), atol(grps[i].id));
    redis_del(mk);
    cJSON *arr = cJSON_GetObjectItem(member_map, grps[i].id);
    if (arr) {
      cJSON *it = NULL;
      cJSON_ArrayForEach(it, arr) redis_sadd(mk, it->valuestring);
    }
  }

  // 8) INCR route:version + PUBLISH config-changed（payload=新版本号）
  long ver = redis_incr(RK_PROXY_ROUTE_VERSION);
  char vbuf[32]; snprintf(vbuf, sizeof(vbuf), "%ld", ver);
  redis_publish(RK_PROXY_CONFIG_CHANGED_CHANNEL, vbuf);

  // 清理
  for (int i = 0; i < ccount; i++) { free(cfgs[i].id); free(cfgs[i].json); }
  for (int i = 0; i < gcount; i++) { free(grps[i].id); free(grps[i].json); }
  free(cfgs); free(grps);
  cJSON_Delete(rel_map);
  cJSON_Delete(member_map);
  cJSON_Delete(live_proxy_ids);
  cJSON_Delete(live_group_ids);
}
