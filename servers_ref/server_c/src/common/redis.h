// Redis 封装（hiredis）。骨架阶段用单连接 + 互斥锁串行化（KISS）
// 生产可改连接池；登录垂直切片 QPS 不高，单连接足够先跑通
// 所有命令失败打印完整上下文（对齐「Redis 默认不失败，但失败必打日志」）

#ifndef QADMIN_REDIS_H
#define QADMIN_REDIS_H

#include <stdbool.h>

// 初始化全局 redis 连接（启动时调用一次），失败 exit(1)
void redis_init(void);

// SET key value EX ttl_sec。ttl_sec<=0 表示不设过期
bool redis_set_ex(const char *key, const char *value, int ttl_sec);

void redis_set_admin_cache(const char *key, const char *value, int ttl_sec);
void redis_set_admin_online(const char *key, const char *online, const char *token, const char *value);
long redis_slide_admin_session(long uid, const char *sid, const char *key, const char *token,
                              int version, long idle, long remaining);
void redis_revoke_admin_session(long uid, const char *sid, const char *token);
void redis_clear_admin_sessions(long uid);

// GET key。成功返回 malloc 串（调用方 free）；key 不存在返回 NULL
char *redis_get(const char *key);

// DEL key
void redis_del(const char *key);

// INCR key 返回新值（失败返回 -1）
long redis_incr(const char *key);

// DECR key 返回新值（失败返回 0）
long redis_decr(const char *key);

// EXPIRE key ttl_sec
void redis_expire(const char *key, int ttl_sec);

// TTL key。返回剩余秒数（-1 无过期时间 / -2 key 不存在，原样返回）；命令失败返回 -1
long redis_ttl(const char *key);

// SADD key member
void redis_sadd(const char *key, const char *member);

// SREM key member，返回移除数量
long redis_srem(const char *key, const char *member);

// SISMEMBER key member
bool redis_sismember(const char *key, const char *member);

// SET key value PX ms NX。成功（拿到锁/写入）返回 true
bool redis_set_px_nx(const char *key, const char *value, int px_ms);

// HSET key field value
void redis_hset(const char *key, const char *field, const char *value);
// HINCRBY key field delta 返回新值（失败返回 0）
long redis_hincrby(const char *key, const char *field, long delta);

// HDEL key field
void redis_hdel(const char *key, const char *field);

// HGET key field。成功返回 malloc 串（调用方 free）；field 不存在返回 NULL
char *redis_hget(const char *key, const char *field);
// SET key value PX ms（无 NX）
void redis_set_px(const char *key, const char *value, int px_ms);

// 版本号原子初始化（首登）：EVAL "SET NX; GET"，返回当前版本号整数（失败 -1）
// 等价契约：EVAL "redis.call('SET',KEYS[1],ARGV[1],'NX'); return redis.call('GET',KEYS[1])" 1 key 1
long redis_version_init(const char *version_key);

// PUBLISH channel message（配置变更广播用）
void redis_publish(const char *channel, const char *message);

// 锁释放 compare-and-delete：EVAL RELEASE_LOCK_LUA（仅当锁 owner==token 时 DEL）
// 逐字对齐 proxy_redis_keys.ts RELEASE_LOCK_LUA，跨后端契约
void redis_release_lock(const char *key, const char *token);

// SCAN MATCH pattern 游标遍历并 DEL 命中 key（禁用 KEYS，对齐 NestJS scanStream）
void redis_scan_del(const char *pattern);

// SCAN MATCH pattern 收集命中 key（禁用 KEYS）。返回 malloc 的 char* 数组（每项与数组本身均需 free），
// *count 写命中数；无命中返回 NULL 且 *count=0
char **redis_scan_keys(const char *pattern, int *count);

// EXISTS key。存在返回 true
bool redis_exists(const char *key);

// TYPE key。返回 malloc 串（"string"/"hash"/"set"/"list"/"zset"/"stream"/"none"），调用方 free；失败返回 NULL
char *redis_type(const char *key);

// SMEMBERS key。返回 malloc 的 char* 数组（每项与数组本身均需 free，用 redis_free_array），
// *count 写成员数；空集返回 NULL 且 *count=0
char **redis_smembers(const char *key, int *count);

// HGETALL key。返回 malloc 的 char* 数组，扁平排布 [field0,val0,field1,val1,...]，
// *count 写元素总数（field+value 个数，偶数）；每项与数组本身均需 free；空 Hash 返回 NULL 且 *count=0
char **redis_hgetall(const char *key, int *count);

// Pipeline HGETALL for a known owner index. Free each row with redis_free_array, then free the outer array.
char ***redis_hgetall_batch(const char *const *keys, int count, int *field_counts);

// 释放 redis_scan_keys / redis_hgetall 返回的字符串数组
void redis_free_array(char **arr, int count);

// ===== 监控只读用（dashboard / resource）=====

// INFO [section]。section 为 NULL/空 取全量。返回 malloc 串（调用方 free），失败返回 NULL
char *redis_info(const char *section);

// DBSIZE。失败返回 0
long redis_dbsize(void);

// LPUSH key value 后 LTRIM key 0 maxlen-1（保留最新 maxlen 条）。同一把锁下两条命令串行
void redis_lpush_trim(const char *key, const char *value, int maxlen);

// LINDEX key index。返回 malloc 串（调用方 free）；不存在返回 NULL
char *redis_lindex(const char *key, long index);

// LRANGE key start stop。返回 malloc 的 char* 数组（每项与数组本身均需 free，用 redis_free_array），
// *count 写元素数；空返回 NULL 且 *count=0
char **redis_lrange(const char *key, long start, long stop, int *count);

// Redis 内存采样单条（MEMORY USAGE / TYPE / TTL）
typedef struct {
  char *key;   // malloc
  long bytes;  // MEMORY USAGE
  char *type;  // malloc（string/hash/set/...）
  long ttl;    // TTL（-1 无过期 / -2 不存在）
} redis_key_mem_t;

// SCAN 采样最多 max 个 key，逐个取 MEMORY USAGE / TYPE / TTL（禁 KEYS）。
// 返回 malloc 的数组，*count 写采样数；无 key 返回 NULL 且 *count=0
redis_key_mem_t *redis_scan_mem_sample(int max, int *count);

// 释放 redis_scan_mem_sample 返回的数组
void redis_free_mem_sample(redis_key_mem_t *arr, int count);

#endif
