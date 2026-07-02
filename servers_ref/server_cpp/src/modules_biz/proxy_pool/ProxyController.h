// 代理池管理控制器 — 路由对齐 NestJS @Controller('proxy')，前缀 /api-cpp
// 读接口仅需 JWT（无权限串，对齐 Go/NestJS）；写接口 biz:proxy:add/edit/remove
// 固定段（init/list/group/config/batch/...）在 {id} 通配前声明
// 范围：CRUD + 分组 + 路由表 + 健康检查 + 压测(stress-test, SSE) + TLS 指纹 + ClickHouse stats（CH 弱依赖降级 503）

#pragma once

#include <drogon/HttpController.h>

class ProxyController : public drogon::HttpController<ProxyController> {
 public:
  METHOD_LIST_BEGIN
  // 固定路径（必须在 {id} 前）
  ADD_METHOD_TO(ProxyController::init, "/api-cpp/proxy/init", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::list, "/api-cpp/proxy/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::routeStats, "/api-cpp/proxy/route-stats", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::healthCheckAll, "/api-cpp/proxy/health-check/all", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::batchCheckUrls, "/api-cpp/proxy/batch-check", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::getHealthCheckConfig, "/api-cpp/proxy/config/health-check", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::updateHealthCheckConfig, "/api-cpp/proxy/config/health-check", drogon::Put,
                "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::getTransportConfig, "/api-cpp/proxy/config/transport", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::updateTransportConfig, "/api-cpp/proxy/config/transport", drogon::Put,
                "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::listGroups, "/api-cpp/proxy/group/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::createGroup, "/api-cpp/proxy/group", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::updateGroup, "/api-cpp/proxy/group/{id}", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::deleteGroup, "/api-cpp/proxy/group/{id}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::batchGetProxyGroups, "/api-cpp/proxy/groups/batch", drogon::Post, "JwtAuthFilter");
  // 压测（固定路径，必须在 {id} 前）。stream 为公开 + ticket 鉴权（EventSource 无法带 JWT 头），无 JwtAuthFilter
  ADD_METHOD_TO(ProxyController::stressTestStart, "/api-cpp/proxy/stress-test", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::stressTestStream, "/api-cpp/proxy/stress-test/stream/{taskId}", drogon::Get);
  ADD_METHOD_TO(ProxyController::stressTestStop, "/api-cpp/proxy/stress-test/stop/{taskId}", drogon::Post,
                "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::stressTestTasks, "/api-cpp/proxy/stress-test/tasks", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::stressTestTargets, "/api-cpp/proxy/stress-test/targets", drogon::Get,
                "JwtAuthFilter");
  // ClickHouse 统计（固定路径，必须在 {id} 前）
  ADD_METHOD_TO(ProxyController::statsDashboard, "/api-cpp/proxy/stats/dashboard", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::statsSwitchLogs, "/api-cpp/proxy/stats/switch-logs", drogon::Get, "JwtAuthFilter");
  // TLS 指纹配置（固定路径，必须在 {id} 前）
  ADD_METHOD_TO(ProxyController::listTlsProfiles, "/api-cpp/proxy/tls-profiles/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::createTlsProfile, "/api-cpp/proxy/tls-profiles", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::testTlsProfile, "/api-cpp/proxy/tls-profiles/test", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::getTlsProfile, "/api-cpp/proxy/tls-profiles/{id}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::updateTlsProfile, "/api-cpp/proxy/tls-profiles/{id}", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::deleteTlsProfile, "/api-cpp/proxy/tls-profiles/{id}", drogon::Delete,
                "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::batchDelete, "/api-cpp/proxy/batch/{ids}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::batchCreate, "/api-cpp/proxy/batch", drogon::Post, "JwtAuthFilter");
  // 单代理 CRUD（{id} 通配在固定段后）
  ADD_METHOD_TO(ProxyController::create, "/api-cpp/proxy", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::checkProxy, "/api-cpp/proxy/{id}/health-check", drogon::Post, "JwtAuthFilter");
  // 质量检测：cpp 不支持（Drogon HttpClient 不支持上游代理隧道），诚实 stub 见 .cc
  ADD_METHOD_TO(ProxyController::qualityCheck, "/api-cpp/proxy/{id}/quality-check", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::getHealthHistory, "/api-cpp/proxy/{id}/health-history", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::clearHealthHistory, "/api-cpp/proxy/{id}/health-history", drogon::Delete,
                "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::getProxyGroups, "/api-cpp/proxy/{id}/groups", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::setProxyGroups, "/api-cpp/proxy/{id}/groups", drogon::Put, "JwtAuthFilter");
  // 单代理 ClickHouse 统计子路径（{id} 后）
  ADD_METHOD_TO(ProxyController::latencyTrend, "/api-cpp/proxy/{id}/latency-trend", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::contextHistory, "/api-cpp/proxy/{id}/context-history", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::contextStats, "/api-cpp/proxy/{id}/context-stats", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::getById, "/api-cpp/proxy/{id}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::update, "/api-cpp/proxy/{id}", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(ProxyController::deleteOne, "/api-cpp/proxy/{id}", drogon::Delete, "JwtAuthFilter");
  METHOD_LIST_END

  void init(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void list(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void routeStats(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getById(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
               std::string id);
  void create(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void batchCreate(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void update(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string id);
  void deleteOne(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                 std::string id);
  void batchDelete(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                   std::string ids);
  // 健康检查
  void checkProxy(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                  std::string id);
  void qualityCheck(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string id);
  void healthCheckAll(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void batchCheckUrls(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getHealthHistory(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                        std::string id);
  void clearHealthHistory(const drogon::HttpRequestPtr& req,
                          std::function<void(const drogon::HttpResponsePtr&)>&& callback, std::string id);
  // 分组
  void listGroups(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void createGroup(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateGroup(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                   std::string id);
  void deleteGroup(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                   std::string id);
  void getProxyGroups(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                      std::string id);
  void setProxyGroups(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                      std::string id);
  void batchGetProxyGroups(const drogon::HttpRequestPtr& req,
                           std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  // 配置
  void getHealthCheckConfig(const drogon::HttpRequestPtr& req,
                            std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateHealthCheckConfig(const drogon::HttpRequestPtr& req,
                               std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getTransportConfig(const drogon::HttpRequestPtr& req,
                          std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateTransportConfig(const drogon::HttpRequestPtr& req,
                             std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  // 压测
  void stressTestStart(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void stressTestStream(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                        std::string taskId);
  void stressTestStop(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                      std::string taskId);
  void stressTestTasks(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void stressTestTargets(const drogon::HttpRequestPtr& req,
                         std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  // ClickHouse 统计
  void statsDashboard(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void statsSwitchLogs(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void latencyTrend(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string id);
  void contextHistory(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                      std::string id);
  void contextStats(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string id);
  // TLS 指纹配置
  void listTlsProfiles(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getTlsProfile(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string id);
  void createTlsProfile(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateTlsProfile(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback, std::string id);
  void deleteTlsProfile(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback, std::string id);
  void testTlsProfile(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
};
