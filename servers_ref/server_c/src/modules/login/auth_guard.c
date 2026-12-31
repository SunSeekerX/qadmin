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
#include <time.h>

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

  // 新多设备凭据独立过期，只有不带 idle 的旧会话可以走 Set。
  char key[128];
  char *stored = redis_get(rk_admin_token(key, sizeof(key), user_id));
  bool matched = stored && strcmp(stored, token) == 0;
  free(stored);
  if (!matched && payload.idle > 0) {
    stored = redis_get(rk_admin_session_token(key, sizeof(key), user_id, payload.sid));
    matched = stored && strcmp(stored, token) == 0;
    free(stored);
  } else if (!matched) {
    matched = redis_sismember(rk_admin_tokens(key, sizeof(key), user_id), token);
  }
  if (!matched) return "SESSION_EXPIRED";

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

  // 普通请求首次进入即检查续期。worker SSE 每帧仍验权，按空闲窗口调整续期间距。
  long now = (long)time(NULL);
  if (now >= ctx->next_session_touch) {
    long ttl = payload.idle > 0
        ? redis_slide_admin_session(user_id, payload.sid, key, token, payload.pv, payload.idle, payload.exp - now)
        : redis_ttl(key);
    if (ttl == -2 || payload.exp <= now) return "SESSION_EXPIRED";
    ctx->max_expire_at = payload.exp;
    ctx->idle_expire_at = ttl < 0 || ttl >= payload.exp - now ? payload.exp : now + ttl;
    long interval = payload.idle > 0 ? payload.idle / 3 : 900;
    ctx->next_session_touch = now + (interval < 15 ? 15 : interval > 900 ? 900 : interval);
  }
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
