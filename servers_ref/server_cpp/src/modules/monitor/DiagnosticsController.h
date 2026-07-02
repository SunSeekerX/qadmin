// 性能诊断管理端控制器 — 路由对齐 NestJS mon_diagnostics.controller，前缀 /api-cpp
// JWT + admin 角色（@RequiresRoles('admin')，Authz::checkRole）；后台 UI 用
// cpu-profile 经总线 dispatch 可采其他可采后端（nestjs/go/rust），本端 cpp 不支持采样

#pragma once

#include <drogon/HttpController.h>

class DiagnosticsController : public drogon::HttpController<DiagnosticsController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(DiagnosticsController::cpuProfile, "/api-cpp/monitor/diagnostics/cpu-profile", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(DiagnosticsController::listWorkers, "/api-cpp/monitor/diagnostics/workers", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(DiagnosticsController::realtime, "/api-cpp/monitor/diagnostics/realtime", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(DiagnosticsController::report, "/api-cpp/monitor/diagnostics/report", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(DiagnosticsController::getDiagKey, "/api-cpp/monitor/diagnostics/diag-key", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(DiagnosticsController::regenerateDiagKey, "/api-cpp/monitor/diagnostics/diag-key/regenerate",
                drogon::Post, "JwtAuthFilter");
  METHOD_LIST_END

  void cpuProfile(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void listWorkers(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void realtime(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void report(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getDiagKey(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void regenerateDiagKey(const drogon::HttpRequestPtr& req,
                         std::function<void(const drogon::HttpResponsePtr&)>&& callback);
};
