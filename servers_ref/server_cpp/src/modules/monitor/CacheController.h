// 缓存监控控制器 — 路由对齐 NestJS @Controller('monitor/cache')，前缀 /api-cpp
// 概览/列表/键值查询权限 monitor:cache:list；清理权限 monitor:cache:remove
// cacheName/cacheKey 含冒号但无斜杠，{param} 单段捕获即可

#pragma once

#include <drogon/HttpController.h>

class CacheController : public drogon::HttpController<CacheController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(CacheController::getRedisInfo, "/api-cpp/monitor/cache", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(CacheController::getNames, "/api-cpp/monitor/cache/getNames", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(CacheController::getKeys, "/api-cpp/monitor/cache/getKeys/{cacheName}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(CacheController::getValue, "/api-cpp/monitor/cache/getValue/{cacheName}/{cacheKey}", drogon::Get,
                "JwtAuthFilter");
  // clearCacheAll 固定路径，须在 clearCacheKey/{cacheKey} 之前声明
  ADD_METHOD_TO(CacheController::clearCacheAll, "/api-cpp/monitor/cache/clearCacheAll", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(CacheController::clearCacheName, "/api-cpp/monitor/cache/clearCacheName/{cacheName}", drogon::Delete,
                "JwtAuthFilter");
  ADD_METHOD_TO(CacheController::clearCacheKey, "/api-cpp/monitor/cache/clearCacheKey/{cacheKey}", drogon::Delete,
                "JwtAuthFilter");
  METHOD_LIST_END

  void getRedisInfo(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getNames(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getKeys(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
               std::string cacheName);
  void getValue(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                std::string cacheName, std::string cacheKey);
  void clearCacheAll(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void clearCacheName(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                      std::string cacheName);
  void clearCacheKey(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string cacheKey);
};
