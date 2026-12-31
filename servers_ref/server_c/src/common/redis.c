// Redis 封装实现（hiredis）。单连接 + pthread 互斥串行化命令
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/env.h"
#include "common/log.h"

#include <hiredis/hiredis.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static redisContext *g_ctx = NULL;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

// 版本号原子初始化 Lua（逐字对齐 NestJS issueToken 的 eval）
static const char *VERSION_LUA =
    "redis.call('SET', KEYS[1], ARGV[1], 'NX'); return redis.call('GET', KEYS[1])";

// 锁释放 compare-and-delete（逐字对齐 proxy_redis_keys.ts RELEASE_LOCK_LUA）
static const char *RELEASE_LOCK_LUA =
    "if redis.call('get',KEYS[1])==ARGV[1] then return redis.call('del',KEYS[1]) else return 0 end";

void redis_init(void) {
  struct timeval tv = { 2, 0 }; // 2s 连接超时
  g_ctx = redisConnectWithTimeout(g_env.redis_host, g_env.redis_port, tv);
  if (g_ctx == NULL || g_ctx->err) {
    log_error("redis", "连接失败: %s", g_ctx ? g_ctx->errstr : "alloc 失败");
    exit(1);
  }
  // AUTH（如配置了密码）
  if (g_env.redis_password && g_env.redis_password[0]) {
    redisReply *r = redisCommand(g_ctx, "AUTH %s", g_env.redis_password);
    if (r == NULL || r->type == REDIS_REPLY_ERROR) {
      log_error("redis", "AUTH 失败");
      exit(1);
    }
    freeReplyObject(r);
  }
  // SELECT db
  redisReply *r = redisCommand(g_ctx, "SELECT %d", g_env.redis_db);
  if (r == NULL || r->type == REDIS_REPLY_ERROR) {
    log_error("redis", "SELECT db 失败");
    exit(1);
  }
  freeReplyObject(r);
}

// 统一执行：调用方持锁。返回 reply（调用方 freeReplyObject），失败返回 NULL 并打印
static redisReply *exec(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  redisReply *r = redisvCommand(g_ctx, fmt, ap);
  va_end(ap);
  if (r == NULL) {
    log_error("redis", "命令执行失败(ctx err=%d %s)", g_ctx->err, g_ctx->errstr);
  }
  return r;
}

bool redis_set_ex(const char *key, const char *value, int ttl_sec) {
  pthread_mutex_lock(&g_lock);
  redisReply *r;
  if (ttl_sec > 0) r = exec("SET %s %s EX %d", key, value, ttl_sec);
  else r = exec("SET %s %s", key, value);
  bool ok = (r != NULL && r->type != REDIS_REPLY_ERROR);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return ok;
}

void redis_set_admin_cache(const char *key, const char *value, int ttl_sec) {
  static const char *script =
      "local ttl = math.max(redis.call('PTTL', KEYS[1]), tonumber(ARGV[2]) * 1000) "
      "return redis.call('SET', KEYS[1], ARGV[1], 'PX', ttl) ";
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("EVAL %s 1 %s %s %d", script, key, value, ttl_sec);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
}

// 登录中间可能查询数据库，在线记录使用凭据的实际剩余时间，不能重建已撤销的记录。
void redis_set_admin_online(const char *key, const char *online, const char *token, const char *value) {
  static const char *script =
      "if redis.call('GET', KEYS[1]) ~= ARGV[1] then return 0 end "
      "local ttl = redis.call('PTTL', KEYS[1]) "
      "if ttl <= 0 then return 0 end "
      "redis.call('SET', KEYS[2], ARGV[2], 'PX', ttl) "
      "return 1 ";
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("EVAL %s 2 %s %s %s %s", script, key, online, token, value);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
}

// 仅在凭据和版本仍匹配时续期，在线记录及共享权限只延长现存键。
long redis_slide_admin_session(long uid, const char *sid, const char *key, const char *token,
                              int version, long idle, long remaining) {
  static const char *script =
      "if redis.call('GET', KEYS[1]) ~= ARGV[1] or redis.call('GET', KEYS[2]) ~= ARGV[2] then return -2 end "
      "local ttl = redis.call('TTL', KEYS[1]) "
      "local idle = tonumber(ARGV[3]) "
      "local step = idle <= 60 and math.max(1, math.floor(idle / 4)) or math.min(3600, math.max(30, math.floor(idle / 24))) "
      "local target = math.min(idle, tonumber(ARGV[4])) "
      "if ttl <= 0 or ttl > idle - step or ttl >= target then return ttl end "
      "redis.call('EXPIRE', KEYS[1], target) "
      "redis.call('EXPIRE', KEYS[3], target) "
      "for i = 4, #KEYS do "
      "  local old = redis.call('TTL', KEYS[i]) "
      "  if old >= 0 and old < target then redis.call('EXPIRE', KEYS[i], target) end "
      "end "
      "return target ";
  char keys[9][128];
  rk_admin_version(keys[0], 128, uid);
  rk_admin_online_session(keys[1], 128, uid, sid);
  rk_admin_name(keys[2], 128, uid);
  rk_admin_nick_name(keys[3], 128, uid);
  rk_admin_dept_id(keys[4], 128, uid);
  rk_admin_dept_name(keys[5], 128, uid);
  rk_admin_permissions(keys[6], 128, uid);
  rk_admin_role_keys(keys[7], 128, uid);
  rk_admin_roles(keys[8], 128, uid);
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("EVAL %s 10 %s %s %s %s %s %s %s %s %s %s %s %d %ld %ld", script,
                       key, keys[0], keys[1], keys[2], keys[3], keys[4], keys[5], keys[6], keys[7], keys[8],
                       token, version, idle, remaining);
  long ttl = r && r->type == REDIS_REPLY_INTEGER ? (long)r->integer : -2;
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return ttl;
}

void redis_revoke_admin_session(long uid, const char *sid, const char *token) {
  static const char *script =
      "local removed = redis.call('SREM', KEYS[1], ARGV[1]) "
      "if redis.call('GET', KEYS[2]) == ARGV[1] then removed = redis.call('DEL', KEYS[2]) end "
      "if redis.call('GET', KEYS[3]) == ARGV[1] then removed = redis.call('DEL', KEYS[3]) end "
      "if removed > 0 then redis.call('DEL', KEYS[4]) end "
      "return removed ";
  char set[128], single[128], device[128], online[128];
  rk_admin_tokens(set, sizeof(set), uid);
  rk_admin_token(single, sizeof(single), uid);
  rk_admin_session_token(device, sizeof(device), uid, sid);
  if (sid[0]) rk_admin_online_session(online, sizeof(online), uid, sid);
  else rk_admin_online(online, sizeof(online), uid);
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("EVAL %s 4 %s %s %s %s %s", script, set, single, device, online, token);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
}

void redis_clear_admin_sessions(long uid) {
  char key[128];
  redis_del(rk_admin_token(key, sizeof(key), uid));
  redis_del(rk_admin_tokens(key, sizeof(key), uid));
  redis_scan_del(rk_admin_session_token(key, sizeof(key), uid, "*"));
  redis_del(rk_admin_online(key, sizeof(key), uid));
  redis_scan_del(rk_admin_online_pattern(key, sizeof(key), uid));
}

char *redis_get(const char *key) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("GET %s", key);
  char *out = NULL;
  if (r && r->type == REDIS_REPLY_STRING) out = strdup(r->str);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return out;
}

void redis_del(const char *key) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("DEL %s", key);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
}

long redis_incr(const char *key) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("INCR %s", key);
  long v = (r && r->type == REDIS_REPLY_INTEGER) ? r->integer : -1;
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return v;
}

long redis_decr(const char *key) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("DECR %s", key);
  long v = (r && r->type == REDIS_REPLY_INTEGER) ? r->integer : 0;
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return v;
}

void redis_expire(const char *key, int ttl_sec) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("EXPIRE %s %d", key, ttl_sec);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
}

long redis_ttl(const char *key) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("TTL %s", key);
  long v = (r && r->type == REDIS_REPLY_INTEGER) ? r->integer : -1;
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return v;
}

void redis_sadd(const char *key, const char *member) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("SADD %s %s", key, member);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
}

long redis_srem(const char *key, const char *member) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("SREM %s %s", key, member);
  long v = (r && r->type == REDIS_REPLY_INTEGER) ? r->integer : 0;
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return v;
}

bool redis_sismember(const char *key, const char *member) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("SISMEMBER %s %s", key, member);
  bool v = (r && r->type == REDIS_REPLY_INTEGER && r->integer == 1);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return v;
}

bool redis_set_px_nx(const char *key, const char *value, int px_ms) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("SET %s %s PX %d NX", key, value, px_ms);
  // NX 未拿到锁时返回 nil（REDIS_REPLY_NIL）；拿到返回 OK 状态
  bool ok = (r != NULL && r->type == REDIS_REPLY_STATUS);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return ok;
}

void redis_hset(const char *key, const char *field, const char *value) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("HSET %s %s %s", key, field, value);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
}

void redis_hdel(const char *key, const char *field) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("HDEL %s %s", key, field);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
}

char *redis_hget(const char *key, const char *field) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("HGET %s %s", key, field);
  char *out = NULL;
  if (r && r->type == REDIS_REPLY_STRING) out = strdup(r->str);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return out;
}

long redis_hincrby(const char *key, const char *field, long delta) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("HINCRBY %s %s %ld", key, field, delta);
  long v = (r && r->type == REDIS_REPLY_INTEGER) ? r->integer : 0;
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return v;
}

void redis_set_px(const char *key, const char *value, int px_ms) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("SET %s %s PX %d", key, value, px_ms);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
}

long redis_version_init(const char *version_key) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("EVAL %s 1 %s 1", VERSION_LUA, version_key);
  long v = -1;
  if (r) {
    if (r->type == REDIS_REPLY_STRING) v = atol(r->str);
    else if (r->type == REDIS_REPLY_INTEGER) v = r->integer;
    freeReplyObject(r);
  }
  pthread_mutex_unlock(&g_lock);
  return v;
}

void redis_publish(const char *channel, const char *message) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("PUBLISH %s %s", channel, message);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
}

void redis_release_lock(const char *key, const char *token) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("EVAL %s 1 %s %s", RELEASE_LOCK_LUA, key, token);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
}

void redis_scan_del(const char *pattern) {
  pthread_mutex_lock(&g_lock);
  char cursor[32] = "0";
  do {
    redisReply *r = exec("SCAN %s MATCH %s COUNT 100", cursor, pattern);
    if (r == NULL || r->type != REDIS_REPLY_ARRAY || r->elements != 2) {
      if (r) freeReplyObject(r);
      break;
    }
    // r->element[0] = 下一游标；r->element[1] = 命中 key 数组
    snprintf(cursor, sizeof(cursor), "%s", r->element[0]->str);
    redisReply *keys = r->element[1];
    for (size_t i = 0; i < keys->elements; i++) {
      redisReply *dr = exec("DEL %s", keys->element[i]->str);
      if (dr) freeReplyObject(dr);
    }
    freeReplyObject(r);
  } while (strcmp(cursor, "0") != 0);
  pthread_mutex_unlock(&g_lock);
}

char **redis_scan_keys(const char *pattern, int *count) {
  pthread_mutex_lock(&g_lock);
  char **out = NULL;
  int n = 0, cap = 0;
  char cursor[32] = "0";
  do {
    redisReply *r = exec("SCAN %s MATCH %s COUNT 200", cursor, pattern);
    if (r == NULL || r->type != REDIS_REPLY_ARRAY || r->elements != 2) {
      if (r) freeReplyObject(r);
      break;
    }
    snprintf(cursor, sizeof(cursor), "%s", r->element[0]->str);
    redisReply *keys = r->element[1];
    for (size_t i = 0; i < keys->elements; i++) {
      if (keys->element[i]->type != REDIS_REPLY_STRING) continue;
      if (n >= cap) {
        cap = cap ? cap * 2 : 16;
        out = realloc(out, sizeof(char *) * cap);
      }
      out[n++] = strdup(keys->element[i]->str);
    }
    freeReplyObject(r);
  } while (strcmp(cursor, "0") != 0);
  pthread_mutex_unlock(&g_lock);
  *count = n;
  return out;
}

bool redis_exists(const char *key) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("EXISTS %s", key);
  bool v = (r && r->type == REDIS_REPLY_INTEGER && r->integer == 1);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return v;
}

char *redis_type(const char *key) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("TYPE %s", key);
  char *out = NULL;
  // TYPE 回 status 串（如 "string"/"none"）
  if (r && (r->type == REDIS_REPLY_STATUS || r->type == REDIS_REPLY_STRING) && r->str) out = strdup(r->str);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return out;
}

char **redis_smembers(const char *key, int *count) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("SMEMBERS %s", key);
  char **out = NULL;
  int n = 0;
  if (r && r->type == REDIS_REPLY_ARRAY && r->elements > 0) {
    out = malloc(sizeof(char *) * r->elements);
    for (size_t i = 0; i < r->elements; i++) {
      if (r->element[i]->type != REDIS_REPLY_STRING) continue;
      out[n++] = strdup(r->element[i]->str);
    }
  }
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  *count = n;
  return out;
}

char **redis_hgetall(const char *key, int *count) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("HGETALL %s", key);
  char **out = NULL;
  int n = 0;
  if (r && r->type == REDIS_REPLY_ARRAY && r->elements > 0) {
    out = malloc(sizeof(char *) * r->elements);
    for (size_t i = 0; i < r->elements; i++) {
      out[n++] = r->element[i]->str ? strdup(r->element[i]->str) : strdup("");
    }
  }
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  *count = n;
  return out;
}

void redis_free_array(char **arr, int count) {
  if (!arr) return;
  for (int i = 0; i < count; i++) free(arr[i]);
  free(arr);
}

char ***redis_hgetall_batch(const char *const *keys, int count, int *field_counts) {
  char ***out = calloc(count, sizeof(*out));
  if (!out) return NULL;
  pthread_mutex_lock(&g_lock);
  int queued = 0;
  for (; queued < count; queued++) {
    if (redisAppendCommand(g_ctx, "HGETALL %s", keys[queued]) != REDIS_OK) {
      log_error("redis", "HGETALL pipeline enqueue failed: %s", g_ctx->errstr);
      break;
    }
  }
  for (int i = 0; i < queued; i++) {
    redisReply *r = NULL;
    if (redisGetReply(g_ctx, (void **)&r) != REDIS_OK || !r) {
      log_error("redis", "HGETALL pipeline read failed: %s", g_ctx->errstr);
    } else if (r->type == REDIS_REPLY_ERROR) {
      log_error("redis", "HGETALL pipeline failed: %s", r->str);
    } else if (r->type == REDIS_REPLY_ARRAY && r->elements) {
      out[i] = calloc(r->elements, sizeof(char *));
      if (out[i]) {
        for (size_t j = 0; j < r->elements; j++) out[i][j] = strdup(r->element[j]->str ? r->element[j]->str : "");
        field_counts[i] = (int)r->elements;
      }
    }
    if (r) freeReplyObject(r);
  }
  pthread_mutex_unlock(&g_lock);
  return out;
}

// ===== 监控只读用（dashboard / resource）=====

char *redis_info(const char *section) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = (section && section[0]) ? exec("INFO %s", section) : exec("INFO");
  char *out = NULL;
  if (r && r->type == REDIS_REPLY_STRING) out = strdup(r->str);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return out;
}

long redis_dbsize(void) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("DBSIZE");
  long v = (r && r->type == REDIS_REPLY_INTEGER) ? r->integer : 0;
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return v;
}

void redis_lpush_trim(const char *key, const char *value, int maxlen) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("LPUSH %s %s", key, value);
  if (r) freeReplyObject(r);
  redisReply *t = exec("LTRIM %s 0 %d", key, maxlen - 1);
  if (t) freeReplyObject(t);
  pthread_mutex_unlock(&g_lock);
}

char *redis_lindex(const char *key, long index) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("LINDEX %s %ld", key, index);
  char *out = NULL;
  if (r && r->type == REDIS_REPLY_STRING) out = strdup(r->str);
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  return out;
}

char **redis_lrange(const char *key, long start, long stop, int *count) {
  pthread_mutex_lock(&g_lock);
  redisReply *r = exec("LRANGE %s %ld %ld", key, start, stop);
  char **out = NULL;
  int n = 0;
  if (r && r->type == REDIS_REPLY_ARRAY && r->elements > 0) {
    out = malloc(sizeof(char *) * r->elements);
    for (size_t i = 0; i < r->elements; i++) {
      out[n++] = r->element[i]->str ? strdup(r->element[i]->str) : strdup("");
    }
  }
  if (r) freeReplyObject(r);
  pthread_mutex_unlock(&g_lock);
  *count = n;
  return out;
}

redis_key_mem_t *redis_scan_mem_sample(int max, int *count) {
  pthread_mutex_lock(&g_lock);
  redis_key_mem_t *out = NULL;
  int n = 0;
  char cursor[32] = "0";
  do {
    redisReply *r = exec("SCAN %s COUNT 200", cursor);
    if (r == NULL || r->type != REDIS_REPLY_ARRAY || r->elements != 2) {
      if (r) freeReplyObject(r);
      break;
    }
    snprintf(cursor, sizeof(cursor), "%s", r->element[0]->str);
    redisReply *keys = r->element[1];
    for (size_t i = 0; i < keys->elements && n < max; i++) {
      if (keys->element[i]->type != REDIS_REPLY_STRING) continue;
      const char *k = keys->element[i]->str;
      // 逐 key 取 MEMORY USAGE / TYPE / TTL（同一把锁下串行，对齐 NestJS pipeline 语义）
      long bytes = 0, ttl = -1;
      char *type = NULL;
      redisReply *mr = exec("MEMORY USAGE %s", k);
      if (mr) { if (mr->type == REDIS_REPLY_INTEGER) bytes = mr->integer; freeReplyObject(mr); }
      redisReply *tr = exec("TYPE %s", k);
      if (tr) { if (tr->type == REDIS_REPLY_STATUS && tr->str) type = strdup(tr->str); freeReplyObject(tr); }
      redisReply *lr = exec("TTL %s", k);
      if (lr) { if (lr->type == REDIS_REPLY_INTEGER) ttl = lr->integer; freeReplyObject(lr); }
      out = realloc(out, sizeof(redis_key_mem_t) * (n + 1));
      out[n].key = strdup(k);
      out[n].bytes = bytes;
      out[n].type = type ? type : strdup("unknown");
      out[n].ttl = ttl;
      n++;
    }
    freeReplyObject(r);
  } while (strcmp(cursor, "0") != 0 && n < max);
  pthread_mutex_unlock(&g_lock);
  *count = n;
  return out;
}

void redis_free_mem_sample(redis_key_mem_t *arr, int count) {
  if (!arr) return;
  for (int i = 0; i < count; i++) { free(arr[i].key); free(arr[i].type); }
  free(arr);
}
