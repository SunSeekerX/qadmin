// 参数配置控制器 — 路由对齐 NestJS @Controller('system/config')，前缀 /api-cpp
// 固定路径(refreshCache/configKey/export)在 {configId} 通配之前声明，避免误匹配

#pragma once

#include <drogon/HttpController.h>

class ConfigController : public drogon::HttpController<ConfigController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(ConfigController::list, "/api-cpp/system/config/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ConfigController::refreshCache, "/api-cpp/system/config/refreshCache", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(ConfigController::exportExcel, "/api-cpp/system/config/export", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(ConfigController::oneByConfigKey, "/api-cpp/system/config/configKey/{configKey}", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(ConfigController::add, "/api-cpp/system/config", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(ConfigController::update, "/api-cpp/system/config", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(ConfigController::remove, "/api-cpp/system/config/{configIds}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(ConfigController::one, "/api-cpp/system/config/{configId}", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void list(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void refreshCache(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void exportExcel(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void oneByConfigKey(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                      std::string configKey);
  void add(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void update(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void remove(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string configIds);
  void one(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
           std::string configId);
};
