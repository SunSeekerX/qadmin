// 日志管理控制器 — 路由对齐 NestJS @Controller('monitor') 下 operlog/* + logininfor/*，前缀 /api-cpp
// 固定路径(list/export/clean)在 {ids} 通配之前声明；日期范围读 params[beginTime]/params[endTime]

#pragma once

#include <drogon/HttpController.h>

class LogController : public drogon::HttpController<LogController> {
 public:
  METHOD_LIST_BEGIN
  // 操作日志
  ADD_METHOD_TO(LogController::operLogList, "/api-cpp/monitor/operlog/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(LogController::exportOperLog, "/api-cpp/monitor/operlog/export", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(LogController::cleanOperLog, "/api-cpp/monitor/operlog/clean", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(LogController::deleteOperLog, "/api-cpp/monitor/operlog/{operLogIds}", drogon::Delete, "JwtAuthFilter");
  // 登录日志
  ADD_METHOD_TO(LogController::logininforList, "/api-cpp/monitor/logininfor/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(LogController::exportLogininfor, "/api-cpp/monitor/logininfor/export", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(LogController::cleanLogininfor, "/api-cpp/monitor/logininfor/clean", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(LogController::deleteLogininfor, "/api-cpp/monitor/logininfor/{logininforIds}", drogon::Delete,
                "JwtAuthFilter");
  METHOD_LIST_END

  void operLogList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void exportOperLog(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void cleanOperLog(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void deleteOperLog(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string operLogIds);
  void logininforList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void exportLogininfor(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void cleanLogininfor(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void deleteLogininfor(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback, std::string logininforIds);
};
