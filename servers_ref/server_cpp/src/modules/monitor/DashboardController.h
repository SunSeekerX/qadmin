// 仪表盘控制器 — 路由对齐 NestJS @Controller('monitor/dashboard') GET，前缀 /api-cpp
// 权限 monitor:dashboard:query（敏感运行面，前端按同权限优雅降级）

#pragma once

#include <drogon/HttpController.h>

class DashboardController : public drogon::HttpController<DashboardController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(DashboardController::getAll, "/api-cpp/monitor/dashboard", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void getAll(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
};
