// AI 诊断公开接口控制器 — 路由对齐 NestJS mon_diag.controller，前缀 /api-cpp
// 持 diag key 免登录访问（无 JwtAuthFilter）：Key 走请求头 X-Diag-Key（不进 URL）
// 公开通道默认关闭（env MON_DIAG_PUBLIC_ENABLED=true 才开），未开时所有端点 404；已开但 Key 无效/未配置时 401
// cpp 本端不支持 CPU 采样：cpu-profile 走总线 dispatch（无 target 采本进程=结构化降级；可指定其他可采后端）

#pragma once

#include <drogon/HttpController.h>

class DiagController : public drogon::HttpController<DiagController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(DiagController::index, "/api-cpp/monitor/diag/index", drogon::Get);
  ADD_METHOD_TO(DiagController::report, "/api-cpp/monitor/diag/report", drogon::Get);
  ADD_METHOD_TO(DiagController::cpuProfile, "/api-cpp/monitor/diag/cpu-profile", drogon::Get);
  ADD_METHOD_TO(DiagController::realtime, "/api-cpp/monitor/diag/realtime", drogon::Get);
  METHOD_LIST_END

  void index(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void report(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void cpuProfile(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void realtime(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
};
