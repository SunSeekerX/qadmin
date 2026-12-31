// JWT HS256 实现，基于 libjwt 经典 API（jwt 1.x）
// payload 字段逐字对齐 NestJS：userId / pv / sid / tenantId + iat + exp
#include "common/jwt_util.h"
#include "common/env.h"

#include <jwt.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

char *jwt_sign(long user_id, int pv, const char *sid, long tenant_id) {
  jwt_t *jwt = NULL;
  if (jwt_new(&jwt) != 0 || jwt == NULL) return NULL;

  time_t now = time(NULL);
  jwt_add_grant_int(jwt, "userId", user_id);
  jwt_add_grant_int(jwt, "pv", pv);
  jwt_add_grant(jwt, "sid", sid);
  jwt_add_grant_int(jwt, "tenantId", tenant_id);
  jwt_add_grant_int(jwt, "iat", (long)now);
  jwt_add_grant_int(jwt, "sat", (long)now);
  jwt_add_grant_int(jwt, "idle", g_env.session_idle);
  jwt_add_grant_int(jwt, "exp", (long)now + g_env.token_period);

  jwt_set_alg(jwt, JWT_ALG_HS256, (const unsigned char *)g_env.jwt_secret, (int)strlen(g_env.jwt_secret));

  char *encoded = jwt_encode_str(jwt); // malloc 的串
  jwt_free(jwt);
  return encoded;
}

// 把已解码 jwt_t 的 grant 填进 out
static void fill_payload(jwt_t *jwt, jwt_payload_t *out) {
  out->user_id = jwt_get_grant_int(jwt, "userId");
  out->pv = (int)jwt_get_grant_int(jwt, "pv");
  out->tenant_id = jwt_get_grant_int(jwt, "tenantId");
  out->idle = jwt_get_grant_int(jwt, "idle");
  out->exp = jwt_get_grant_int(jwt, "exp");
  const char *sid = jwt_get_grant(jwt, "sid");
  if (sid) {
    strncpy(out->sid, sid, sizeof(out->sid) - 1);
    out->sid[sizeof(out->sid) - 1] = '\0';
  } else {
    out->sid[0] = '\0';
  }
}

bool jwt_verify(const char *token, jwt_payload_t *out) {
  jwt_t *jwt = NULL;
  // jwt_decode 校验签名；libjwt 在 decode 时不强制校验 exp，需手动比对
  if (jwt_decode(&jwt, token, (const unsigned char *)g_env.jwt_secret, (int)strlen(g_env.jwt_secret)) != 0) {
    if (jwt) jwt_free(jwt);
    return false;
  }
  if (jwt_get_alg(jwt) != JWT_ALG_HS256) {
    jwt_free(jwt);
    return false;
  }
  long exp = jwt_get_grant_int(jwt, "exp");
  if ((long)time(NULL) >= exp) {
    jwt_free(jwt);
    return false; // 已过期
  }
  fill_payload(jwt, out);
  jwt_free(jwt);
  return true;
}

bool jwt_parse_ignore_expiry(const char *token, jwt_payload_t *out) {
  jwt_t *jwt = NULL;
  if (jwt_decode(&jwt, token, (const unsigned char *)g_env.jwt_secret, (int)strlen(g_env.jwt_secret)) != 0) {
    if (jwt) jwt_free(jwt);
    return false;
  }
  fill_payload(jwt, out);
  jwt_free(jwt);
  return true;
}
