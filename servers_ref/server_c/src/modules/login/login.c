// 登录端点：login / logout，含 issueToken + getInfo 权限缓存回填
// 逐字对齐 NestJS LoginService.issueToken / getInfo / logout
#include "handlers.h"
#include "common/jwt_util.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/db.h"
#include "modules/monitor/db_monlog.h"
#include "modules/system/db_tenant.h"
#include "common/env.h"

#include <cjson/cJSON.h>
#include <bcrypt/bcrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define ADMIN_TOKEN_TTL (g_env.token_period)

// 强随机 hex 串：优先读 /dev/urandom，失败回退 rand（一次性播种）。out 至少 size 字节
static void rand_hex(char *out, int size) {
  static const char *hex = "0123456789abcdef";
  int n = size - 1;
  FILE *f = fopen("/dev/urandom", "rb");
  if (f) {
    for (int i = 0; i < n; i++) {
      int c = fgetc(f);
      out[i] = hex[(c < 0 ? 0 : c) & 0xF];
    }
    fclose(f);
  } else {
    static int seeded = 0;
    if (!seeded) { srand((unsigned)(time(NULL) ^ (long)(size_t)&seeded)); seeded = 1; }
    for (int i = 0; i < n; i++) out[i] = hex[rand() & 0xF];
  }
  out[n] = '\0';
}

// 生成 sessionId：uuid 去横线取前 12 位（用强随机 hex，避免同秒碰撞）
static void gen_session_id(char *out, int size) {
  rand_hex(out, size);
}

// 极简 UA → browser/os（够前端登录日志展示；完整 UAParser 见 knownGap）
static void parse_ua(const char *ua, char *browser, int bsize, char *os, int osize) {
  ua = ua ? ua : "";
  if (strstr(ua, "Edg")) snprintf(browser, bsize, "Edge");
  else if (strstr(ua, "Chrome")) snprintf(browser, bsize, "Chrome");
  else if (strstr(ua, "Firefox")) snprintf(browser, bsize, "Firefox");
  else if (strstr(ua, "Safari")) snprintf(browser, bsize, "Safari");
  else if (strstr(ua, "curl")) snprintf(browser, bsize, "curl");
  else snprintf(browser, bsize, "Unknown");
  if (strstr(ua, "Windows")) snprintf(os, osize, "Windows");
  else if (strstr(ua, "Mac OS") || strstr(ua, "Macintosh")) snprintf(os, osize, "macOS");
  else if (strstr(ua, "Android")) snprintf(os, osize, "Android");
  else if (strstr(ua, "iPhone") || strstr(ua, "iPad")) snprintf(os, osize, "iOS");
  else if (strstr(ua, "Linux")) snprintf(os, osize, "Linux");
  else snprintf(os, osize, "Unknown");
}

// 内网/外网粗判（无 IP 库，对齐种子数据语义：私网段 → 内网）
static const char *ip_location(const char *ip) {
  if (!ip) return "未知";
  if (strncmp(ip, "127.", 4) == 0 || strncmp(ip, "10.", 3) == 0 || strncmp(ip, "192.168.", 8) == 0 ||
      strncmp(ip, "172.", 4) == 0 || strcmp(ip, "::1") == 0)
    return "内网";
  return "外网";
}

// 写权限缓存（对齐 getInfo 的 pipeline SET，TTL 对齐 token）
static void cache_user_info(long user_id, const char *jwt_unused) {
  (void)jwt_unused;
  char keybuf[128];
  int ttl = ADMIN_TOKEN_TTL;

  db_user_info_t info = db_find_user_info(user_id);
  if (!info.found) return;

  // 角色键 + role_id
  char role_keys[16][64];
  int rk_n = db_find_role_keys(user_id, role_keys, 16);
  long role_ids[16];
  int ri_n = db_find_role_ids(user_id, role_ids, 16);

  // 权限：admin → ["*:*:*"]，否则按角色取去重 perms
  int is_admin = 0;
  for (int i = 0; i < rk_n; i++) if (strcmp(role_keys[i], "admin") == 0) is_admin = 1;
  char *perms_json;
  if (is_admin) {
    perms_json = strdup("[\"*:*:*\"]");
  } else if (rk_n == 0) {
    perms_json = strdup("[]");
  } else {
    perms_json = db_perms_by_roles_json(role_ids, ri_n);
  }

  // role_keys JSON 数组
  cJSON *rk_arr = cJSON_CreateArray();
  for (int i = 0; i < rk_n; i++) cJSON_AddItemToArray(rk_arr, cJSON_CreateString(role_keys[i]));
  char *rk_json = cJSON_PrintUnformatted(rk_arr);
  cJSON_Delete(rk_arr);

  char dept_id_str[32];
  snprintf(dept_id_str, sizeof(dept_id_str), "%s", info.dept_id ? "" : "");
  if (info.dept_id) snprintf(dept_id_str, sizeof(dept_id_str), "%ld", info.dept_id);

  redis_set_ex(rk_admin_name(keybuf, sizeof(keybuf), user_id), info.user_name, ttl);
  redis_set_ex(rk_admin_nick_name(keybuf, sizeof(keybuf), user_id), info.nick_name, ttl);
  redis_set_ex(rk_admin_dept_id(keybuf, sizeof(keybuf), user_id), dept_id_str, ttl);
  redis_set_ex(rk_admin_dept_name(keybuf, sizeof(keybuf), user_id), info.dept_name, ttl);
  redis_set_ex(rk_admin_permissions(keybuf, sizeof(keybuf), user_id), perms_json, ttl);
  redis_set_ex(rk_admin_role_keys(keybuf, sizeof(keybuf), user_id), rk_json, ttl);
  // roles 缓存存完整角色对象数组 {roleId, roleKey, dataScope}（对齐 NestJS user.roles，供 DataScope 用）
  char *roles_json = db_find_role_objs_json(user_id);
  redis_set_ex(rk_admin_roles(keybuf, sizeof(keybuf), user_id), roles_json, ttl);
  free(roles_json);

  free(perms_json);
  free(rk_json);
}

// 发放令牌（账号密码登录后）。返回 malloc 的 JWT 串（调用方 free），失败 NULL。
// 成功时把 sid 通过 out_sid 回传给调用方写 online 会话
static char *issue_token(long user_id, long tenant_id, char *out_sid, int sid_size) {
  char keybuf[128];

  // 原子版本号（首登 SET NX 写 1，已存在读回）
  long version = redis_version_init(rk_admin_version(keybuf, sizeof(keybuf), user_id));
  if (version < 0) version = 1;

  char sid[16];
  gen_session_id(sid, sizeof(sid));
  if (out_sid) snprintf(out_sid, sid_size, "%s", sid);

  char *jwt = jwt_sign(user_id, (int)version, sid, tenant_id);
  if (!jwt) return NULL;

  int ttl = ADMIN_TOKEN_TTL;
  if (db_user_allow_multi_session(user_id)) {
    // 多会话：清旧单键 + online，用 Set
    redis_del(rk_admin_online(keybuf, sizeof(keybuf), user_id));
    redis_del(rk_admin_token(keybuf, sizeof(keybuf), user_id));
    rk_admin_tokens(keybuf, sizeof(keybuf), user_id);
    redis_sadd(keybuf, jwt);
    redis_expire(keybuf, ttl);
  } else {
    // 单会话：覆盖旧 token（online 会话清理见 knownGaps，骨架删旧单键）
    redis_del(rk_admin_online(keybuf, sizeof(keybuf), user_id));
    redis_set_ex(rk_admin_token(keybuf, sizeof(keybuf), user_id), jwt, ttl);
  }

  // 回填权限缓存
  cache_user_info(user_id, jwt);
  return jwt;
}

// 写 online 会话键 qadmin:admin:online:{userId}:{sessionId}（对齐 NestJS addLogininfor 成功分支）
static void write_online_session(long user_id, const char *sid, const char *jwt, http_ctx_t *ctx,
                                 const char *user_name, const char *ipaddr, const char *location,
                                 const char *browser, const char *os, const char *dept_name) {
  (void)ctx;
  char keybuf[160];
  rk_admin_online_session(keybuf, sizeof(keybuf), user_id, sid);
  // loginTime：UTC now，yyyy-MM-dd'T'HH:mm:ss（对齐 NestJS DateTime.now().toFormat，进程恒 UTC）
  char login_time[24];
  time_t t = time(NULL);
  struct tm g; gmtime_r(&t, &g);
  strftime(login_time, sizeof(login_time), "%Y-%m-%dT%H:%M:%S", &g);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "userName", user_name ? user_name : "");
  cJSON_AddStringToObject(o, "ipaddr", ipaddr ? ipaddr : "");
  cJSON_AddStringToObject(o, "loginLocation", location ? location : "");
  cJSON_AddStringToObject(o, "browser", browser ? browser : "");
  cJSON_AddStringToObject(o, "os", os ? os : "");
  cJSON_AddStringToObject(o, "status", "0");
  cJSON_AddStringToObject(o, "msg", "登录成功");
  cJSON_AddStringToObject(o, "loginTime", login_time);
  cJSON_AddStringToObject(o, "tokenId", keybuf);
  cJSON_AddStringToObject(o, "deptName", dept_name ? dept_name : "");
  cJSON_AddStringToObject(o, "sessionId", sid);
  cJSON_AddStringToObject(o, "jwtToken", jwt ? jwt : "");
  char *json = cJSON_PrintUnformatted(o);
  if (json) { redis_set_ex(keybuf, json, ADMIN_TOKEN_TTL); free(json); }
  cJSON_Delete(o);
}

enum MHD_Result handle_login(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;

  // 解析 body：username / password / uuid / code
  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  const char *username = NULL, *password = NULL, *uuid = NULL, *code = NULL;
  if (body) {
    cJSON *u = cJSON_GetObjectItem(body, "username");
    cJSON *p = cJSON_GetObjectItem(body, "password");
    cJSON *uu = cJSON_GetObjectItem(body, "uuid");
    cJSON *cc = cJSON_GetObjectItem(body, "code");
    if (cJSON_IsString(u)) username = u->valuestring;
    if (cJSON_IsString(p)) password = p->valuestring;
    if (cJSON_IsString(uu)) uuid = uu->valuestring;
    if (cJSON_IsString(cc)) code = cc->valuestring;
  }
  if (!username || !password) {
    if (body) cJSON_Delete(body);
    return http_send_biz_error(conn, lang, "USER_PASSWORD_ERROR");
  }

  // 租户：tenant-id 头（tenant_enable 时）
  long client_tenant = -1;
  if (g_env.tenant_enable) {
    if (!ctx->tenant_id_hdr || ctx->tenant_id_hdr[0] == '\0') {
      if (body) cJSON_Delete(body);
      return http_send_biz_error(conn, lang, "TENANT_MISSING");
    }
    client_tenant = atol(ctx->tenant_id_hdr);
    // 校验租户存在/未停用/未过期（对齐 NestJS LocalStrategy.validate → validTenant）
    const char *terr = db_tenant_valid(client_tenant);
    if (terr) {
      if (body) cJSON_Delete(body);
      return http_send_biz_error(conn, lang, terr);
    }
  }

  // UA / 位置（登录日志 + online 会话用）
  char browser[64], os[64];
  parse_ua(ctx->user_agent, browser, sizeof(browser), os, sizeof(os));
  const char *location = ip_location(ctx->client_ip);

  // 验证码闸门：失败次数 >= 3 需验证码
  if (auth_login_attempts(ctx->client_ip) >= 3) {
    if (!auth_check_captcha(uuid, code)) {
      if (body) cJSON_Delete(body);
      return http_send_biz_error(conn, lang, "CAPTCHA_ERROR");
    }
  }

  // 查用户 + bcrypt 校验
  db_login_user_t user = db_find_login_user(username, client_tenant);
  int ok = 0;
  if (user.found) {
    // libbcrypt: bcrypt_checkpw 返回 0 表示匹配
    ok = (bcrypt_checkpw(password, user.password) == 0);
  }
  if (!ok) {
    auth_increment_login_attempts(ctx->client_ip);
    // 失败登录落 mon_logininfor(status='1')，对齐 NestJS LocalAuthGuard.handleRequest
    db_logininfor_insert(username, ctx->client_ip, location, browser, os,
                         user.found ? "密码错误" : "用户不存在", false);
    if (body) cJSON_Delete(body);
    return http_send_biz_error(conn, lang, "USER_PASSWORD_ERROR");
  }

  auth_reset_login_attempts(ctx->client_ip);
  long tenant_id = g_env.tenant_enable ? user.tenant_id : 0;
  char sid[16] = { 0 };
  char *jwt = issue_token(user.user_id, tenant_id, sid, sizeof(sid));
  if (!jwt) {
    if (body) cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "token 签发失败");
  }

  // 成功登录：落 mon_logininfor(status='0') + 写 online 会话键（监控「在线用户」「登录日志」数据源）
  db_user_info_t uinfo = db_find_user_info(user.user_id);
  db_logininfor_insert(username, ctx->client_ip, location, browser, os, "登录成功", true);
  write_online_session(user.user_id, sid, jwt, ctx,
                       uinfo.found ? uinfo.user_name : username,
                       ctx->client_ip, location, browser, os,
                       uinfo.found ? uinfo.dept_name : "");
  if (body) cJSON_Delete(body);

  // 成功信封 { code:200, msg, data:{ token } }（token 包进 data，对齐 NestJS login 返回 { token }）
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "token", jwt);
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  free(jwt);
  return ret;
}

enum MHD_Result handle_logout(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  if (ctx->authorization && strncmp(ctx->authorization, "Bearer ", 7) == 0) {
    const char *token = ctx->authorization + 7;
    jwt_payload_t payload;
    if (jwt_parse_ignore_expiry(token, &payload)) {
      long user_id = payload.user_id;
      char keybuf[128];
      // 先尝试从 Set 移除（多会话）
      long removed = redis_srem(rk_admin_tokens(keybuf, sizeof(keybuf), user_id), token);
      if (removed == 0) {
        // 单会话：值相等才删
        char *stored = redis_get(rk_admin_token(keybuf, sizeof(keybuf), user_id));
        if (stored && strcmp(stored, token) == 0) {
          redis_del(rk_admin_token(keybuf, sizeof(keybuf), user_id));
        }
        if (stored) free(stored);
      }
      // 清当前会话 online key
      if (payload.sid[0]) {
        redis_del(rk_admin_online_session(keybuf, sizeof(keybuf), user_id, payload.sid));
      }
      redis_del(rk_admin_online(keybuf, sizeof(keybuf), user_id));
    }
  }
  return http_send_ok(conn, lang, NULL);
}
