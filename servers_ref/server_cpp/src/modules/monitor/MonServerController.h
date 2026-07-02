// 服务监控控制器 — 路由对齐 NestJS @Controller('monitor') GET server，前缀 /api-cpp
// 权限 monitor:server:query；返回 {cpu,mem,sys,sysFiles,node}

#pragma once

#include <drogon/HttpController.h>

class MonServerController : public drogon::HttpController<MonServerController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(MonServerController::data, "/api-cpp/monitor/server", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void data(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
};
