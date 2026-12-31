// JWT HS256（对齐 NestJS @nestjs/jwt）。payload 字段逐字：
//   { userId:int, pv:int, sid:string, tenantId:int, sat, idle }
//   exp = iat + token_period 秒；secret = g_env.jwt_secret
// 校验链的 Redis/DB 部分在 handler 层，本模块只做验签+过期+取字段

#ifndef QADMIN_JWT_UTIL_H
#define QADMIN_JWT_UTIL_H

#include <stdbool.h>

// 签发 token。成功返回 malloc 的字符串（调用方 free），失败返回 NULL
char *jwt_sign(long user_id, int pv, const char *sid, long tenant_id);

// 解析结果
typedef struct {
  long user_id;
  int pv;
  char sid[64];
  long tenant_id;
  long idle;
  long exp;
} jwt_payload_t;

// 验签 + 过期校验，成功填充 out 返回 true；失败返回 false
bool jwt_verify(const char *token, jwt_payload_t *out);

// 忽略过期的解析（仅验签，用于 logout 清服务端态）。成功填充 out 返回 true
bool jwt_parse_ignore_expiry(const char *token, jwt_payload_t *out);

#endif
