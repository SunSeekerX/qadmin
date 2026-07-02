// JWT 守卫 + 登录失败计数 + 验证码校验
// 校验链逐字对齐 NestJS AuthService.validateToken / sys_auth.strategy.ts
#include "handlers.h"
#include "common/jwt_util.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/db.h"
#include "common/env.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

const char *auth_guard(http_ctx_t *ctx) {
  if (!ctx->authorization || strncmp(ctx->authorization, "Bearer ", 7) != 0) {
    return "SESSION_EXPIRED";
  }
  const char *token = ctx->authorization + 7;

  // 1. 验签 + 过期
  jwt_payload_t payload;
  if (!jwt_verify(token, &payload)) return "SESSION_EXPIRED";

  long user_id = payload.user_id;
  char keybuf[128];

  // 2. Redis 取 token：单键 == 或 多会话 Set 成员
  char *single = redis_get(rk_admin_token(keybuf, sizeof(keybuf), user_id));
  int matched = (single && strcmp(single, token) == 0);
  if (single) free(single);
  if (!matched) {
    if (!redis_sismember(rk_admin_tokens(keybuf, sizeof(keybuf), user_id), token)) {
      return "SESSION_EXPIRED";
    }
  }

  // 3. 比对密码版本号
  char *ver = redis_get(rk_admin_version(keybuf, sizeof(keybuf), user_id));
  int stored_pv = ver ? atoi(ver) : -1;
  if (ver) free(ver);
  if (stored_pv != payload.pv) return "USER_INFO_CHANGED";

  // 4. DB 回源：用户存在/未删除/未停用 + 租户回绑
  db_auth_row_t row = db_find_auth_row(user_id);
  if (!row.found || strcmp(row.del_flag, "0") != 0) return "USER_NOT_EXIST";
  if (strcmp(row.status, "0") != 0) return "USER_DISABLED";
  if (g_env.tenant_enable && row.tenant_id != payload.tenant_id) return "TENANT_CHANGED";

  ctx->auth_user_id = user_id;
  ctx->auth_tenant_id = row.tenant_id;
  return NULL;
}

int auth_login_attempts(const char *ip) {
  char keybuf[128];
  char *v = redis_get(rk_admin_login_attempts(keybuf, sizeof(keybuf), ip));
  int n = v ? atoi(v) : 0;
  if (v) free(v);
  return n;
}

void auth_increment_login_attempts(const char *ip) {
  char keybuf[128];
  rk_admin_login_attempts(keybuf, sizeof(keybuf), ip);
  redis_incr(keybuf);
  redis_expire(keybuf, RK_TTL_LOGIN_ATTEMPTS);
}

void auth_reset_login_attempts(const char *ip) {
  char keybuf[128];
  redis_del(rk_admin_login_attempts(keybuf, sizeof(keybuf), ip));
}

int auth_check_captcha(const char *uuid, const char *code) {
  if (!uuid || !code) return 0;
  char keybuf[128];
  rk_captcha(keybuf, sizeof(keybuf), uuid);
  char *stored = redis_get(keybuf);
  int ok = (stored && strcasecmp(stored, code) == 0);
  if (stored) free(stored);
  if (ok) redis_del(keybuf); // 取出即删
  return ok;
}
