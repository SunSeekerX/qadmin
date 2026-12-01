// Worker 监控控制器 — 路由对齐 NestJS @Controller('monitor/worker')，前缀 /api-cpp
// list/metrics 跨语言聚合 qadmin:workers；trends 本端实时趋势 + 跨 worker 快照聚合
// 权限串 monitor:resource:list（对齐 NestJS MonWorkerController）

#pragma once

#include <drogon/HttpController.h>

class WorkerController : public drogon::HttpController<WorkerController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(WorkerController::stream, "/api-cpp/monitor/dashboard/worker-stream", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(WorkerController::getWorkerList, "/api-cpp/monitor/worker/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(WorkerController::getAllWorkerMetrics, "/api-cpp/monitor/worker/metrics", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(WorkerController::getTrends, "/api-cpp/monitor/worker/trends", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void stream(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);

  void getWorkerList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getAllWorkerMetrics(const drogon::HttpRequestPtr& req,
                           std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getTrends(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
};
