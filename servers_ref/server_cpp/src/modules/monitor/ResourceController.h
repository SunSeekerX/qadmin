// 资源监控控制器 — 路由对齐 NestJS @Controller('monitor/resource')，前缀 /api-cpp
// 全部权限 monitor:resource:list；趋势/历史读快照表与 redis List

#pragma once

#include <drogon/HttpController.h>

class ResourceController : public drogon::HttpController<ResourceController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(ResourceController::getTableSizes, "/api-cpp/monitor/resource/table-sizes", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(ResourceController::getTableSizeTrend, "/api-cpp/monitor/resource/table-sizes/trend", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(ResourceController::getRedisMemory, "/api-cpp/monitor/resource/redis-memory", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(ResourceController::getRedisMemoryHistory, "/api-cpp/monitor/resource/redis-memory/history",
                drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void getTableSizes(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getTableSizeTrend(const drogon::HttpRequestPtr& req,
                         std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getRedisMemory(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getRedisMemoryHistory(const drogon::HttpRequestPtr& req,
                             std::function<void(const drogon::HttpResponsePtr&)>&& callback);
};
