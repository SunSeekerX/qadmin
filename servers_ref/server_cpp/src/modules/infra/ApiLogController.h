// API 日志控制器 — 路由对齐 NestJS @Controller('infra/api-log')，前缀 /api-cpp
// 静态/具体段路由须在参数路由之前声明

#pragma once

#include <drogon/HttpController.h>

class ApiLogController : public drogon::HttpController<ApiLogController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(ApiLogController::accessList, "/api-cpp/infra/api-log/access/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ApiLogController::errorList, "/api-cpp/infra/api-log/error/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ApiLogController::cleanAccess, "/api-cpp/infra/api-log/access/clean", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(ApiLogController::process, "/api-cpp/infra/api-log/error/{id}/process", drogon::Put, "JwtAuthFilter");
  METHOD_LIST_END

  void accessList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void errorList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void cleanAccess(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void process(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
               std::string id);
};
