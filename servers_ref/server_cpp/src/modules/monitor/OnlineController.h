// 在线用户控制器 — 路由对齐 NestJS @Controller('monitor/online')，前缀 /api-cpp
// list 在 {tokenKey} 通配之前声明；tokenKey 是完整 online key 字符串(含冒号)，用尾通配捕获全段

#pragma once

#include <drogon/HttpController.h>

class OnlineController : public drogon::HttpController<OnlineController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(OnlineController::online, "/api-cpp/monitor/online/list", drogon::Get, "JwtAuthFilter");
  // tokenKey 含冒号(qadmin:admin:online:{userId}:{sid})，用尾通配 {1} 捕获整段
  ADD_METHOD_TO(OnlineController::deletOnline, "/api-cpp/monitor/online/{tokenKey}", drogon::Delete, "JwtAuthFilter");
  METHOD_LIST_END

  void online(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void deletOnline(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                   std::string tokenKey);
};
