// 在线用户监控端点（列表查询 + 强退）。逐字对齐 NestJS mon_online.service.ts + mon_online.controller.ts
// 列表：SCAN qadmin:admin:online:*（禁 KEYS）→ GET 每条 → 反序列化（系统边界，防损坏 JSON）→ 按 ip/userName 过滤
//       响应投影剔除 jwtToken/sessionId（对齐 server_go ResOnlineUser，不回吐登录凭证）
// 强退：删对应 token（单键 ==/多会话 Set 移除）+ 删该 online key
// 路由经 register_online_routes 统一接入 router.c（签名对齐 register_notice_routes）
#include "handlers.h"
#include "common/authz.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// online key 前缀（对齐 NestJS AdminKeyPrefix.online，强退时据此从 key 解析 userId）
#define ONLINE_PREFIX "qadmin:admin:online:"

// 取查询参数（缺失返回 NULL）
static const char *qp(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// substring 包含判定：needle 为空/NULL → 视为匹配（对齐 includes('')）
static bool contains(const char *hay, const char *needle) {
  if (!needle || !needle[0]) return true;
  if (!hay) return false;
  return strstr(hay, needle) != NULL;
}

// 当前 UTC + expire_sec 秒 → yyyy-MM-dd'T'HH:mm:ss（格式对齐同记录的 loginTime，见 login.c；gmtime 不用 localtime）
static void expire_time_utc(char *out, int size, long expire_sec) {
  time_t t = time(NULL) + (time_t)expire_sec;
  struct tm g;
  gmtime_r(&t, &g);
  strftime(out, size, "%Y-%m-%dT%H:%M:%S", &g);
}

// GET /monitor/online/list 查询在线用户
static enum MHD_Result do_online_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:online:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  const char *ipaddr = qp(conn, "ipaddr");
  const char *user_name = qp(conn, "userName");

  int key_count = 0;
  char **keys = redis_scan_keys(AdminKeys_online_all_pattern, &key_count);

  cJSON *rows = cJSON_CreateArray();
  for (int i = 0; i < key_count; i++) {
    char *val = redis_get(keys[i]);
    if (!val) continue;
    // Redis 反序列化是系统边界：防损坏/跨语言格式不一致的 JSON
    cJSON *obj = cJSON_Parse(val);
    free(val);
    if (!obj) continue;

    cJSON *un = cJSON_GetObjectItem(obj, "userName");
    const char *un_str = (cJSON_IsString(un) && un->valuestring) ? un->valuestring : NULL;
    cJSON *ip = cJSON_GetObjectItem(obj, "ipaddr");
    const char *ip_str = (cJSON_IsString(ip) && ip->valuestring) ? ip->valuestring : NULL;

    // NestJS：仅当 data.userName 存在才计入；再按 ip/userName 子串过滤
    if (!un_str || !contains(ip_str, ipaddr) || !contains(un_str, user_name)) {
      cJSON_Delete(obj);
      continue;
    }
    // 投影：剔除 jwtToken/sessionId（不回吐登录凭证）
    cJSON_DeleteItemFromObject(obj, "jwtToken");
    cJSON_DeleteItemFromObject(obj, "sessionId");
    // TTL 取会话剩余有效期（写入侧 TTL = token_period，与 JWT exp 同源）
    // 负值两种：-1 无过期时间、-2 恰在 GET 与 TTL 之间过期；后者 GET 既已拿到值，按 0 表达"即将失效"
    long ttl = redis_ttl(keys[i]);
    long expire_sec = (ttl == -2) ? 0 : ttl;
    cJSON_AddNumberToObject(obj, "expireSec", (double)expire_sec);
    if (expire_sec >= 0) {
      char expire_time[24];
      expire_time_utc(expire_time, sizeof(expire_time), expire_sec);
      cJSON_AddStringToObject(obj, "expireTime", expire_time);
    } else {
      cJSON_AddStringToObject(obj, "expireTime", "");
    }
    cJSON_AddItemToArray(rows, obj);
  }
  redis_free_array(keys, key_count);

  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "rows", rows);
  cJSON_AddNumberToObject(data, "total", (double)cJSON_GetArraySize(rows));
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

// DELETE /monitor/online/:tokenKey 单条强退（只踢该 session，不影响同用户其他会话）
static enum MHD_Result do_force_logout(struct MHD_Connection *conn, http_ctx_t *ctx, const char *token_key) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:online:forceLogout";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  char *raw = redis_get(token_key);
  if (!raw) return http_send_ok(conn, lang, NULL); // 已不在线，幂等返回成功

  cJSON *obj = cJSON_Parse(raw);
  free(raw);
  if (obj) {
    cJSON *jt = cJSON_GetObjectItem(obj, "jwtToken");
    if (cJSON_IsString(jt) && jt->valuestring && jt->valuestring[0]) {
      const char *jwt = jt->valuestring;
      // 从 key 解析 userId：剥 online 前缀后取第一段（兼容 {userId} 与 {userId}:{sessionId}）
      long user_id = 0;
      if (strncmp(token_key, ONLINE_PREFIX, strlen(ONLINE_PREFIX)) == 0) {
        user_id = atol(token_key + strlen(ONLINE_PREFIX));
      }
      if (user_id > 0) {
        char keybuf[128];
        // 单会话：值相等才删
        char *single = redis_get(rk_admin_token(keybuf, sizeof(keybuf), user_id));
        if (single && strcmp(single, jwt) == 0) {
          redis_del(rk_admin_token(keybuf, sizeof(keybuf), user_id));
        }
        if (single) free(single);
        // 多会话 Set：移除该条 token
        redis_srem(rk_admin_tokens(keybuf, sizeof(keybuf), user_id), jwt);
      }
    }
    cJSON_Delete(obj);
  }

  // 只删这条 online key
  redis_del(token_key);
  return http_send_ok(conn, lang, NULL);
}

// ========== 路由分发（主控在 router.c 调用）==========
enum MHD_Result register_online_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/monitor/online";
  size_t blen = strlen(base);
  int is_online = strcmp(p, base) == 0 || strncmp(p, "/monitor/online/", 16) == 0;
  if (!is_online) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 全部端点需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen; // "" | "/list" | "/{tokenKey}"

  if (strcmp(m, "GET") == 0 && strcmp(rest, "/list") == 0) return do_online_list(conn, ctx);

  // DELETE /monitor/online/{tokenKey}：tokenKey 即完整 online key（含冒号），直接整段传入
  if (strcmp(m, "DELETE") == 0 && rest[0] == '/' && rest[1]) {
    return do_force_logout(conn, ctx, rest + 1);
  }

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}
