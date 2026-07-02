// JWT 守卫（Drogon HttpFilter）— 对齐 NestJS JwtStrategy + sys_auth.service.validateToken / C# JwtAuthMiddleware
// 校验链：验签+过期 → Redis token 在场(单键==或Set成员) → pv == version → DB 回源 del_flag/status/tenant
// 通过则把 userId/tenantId 存入请求属性供 controller 读取；失败返回 401 信封

#pragma once

#include <drogon/HttpFilter.h>

class JwtAuthFilter : public drogon::HttpFilter<JwtAuthFilter> {
 public:
  void doFilter(const drogon::HttpRequestPtr& req, drogon::FilterCallback&& fcb,
                drogon::FilterChainCallback&& fccb) override;
};
