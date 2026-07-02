// 社交登录控制器 — 路由对齐 NestJS @Controller('system/social')，前缀 /api-cpp
// authorize-url / login 公开（无 JwtAuthFilter）；bind/unbind/my-binds 需登录；client CRUD 需权限
// 固定路径在 client/{id} 通配之前声明

#pragma once

#include <drogon/HttpController.h>

class SocialController : public drogon::HttpController<SocialController> {
 public:
  METHOD_LIST_BEGIN
  // 公开（社交登录无需先登录）
  ADD_METHOD_TO(SocialController::authorizeUrl, "/api-cpp/system/social/authorize-url", drogon::Get);
  ADD_METHOD_TO(SocialController::login, "/api-cpp/system/social/login", drogon::Post);
  // 需登录
  ADD_METHOD_TO(SocialController::bind, "/api-cpp/system/social/bind", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(SocialController::myBinds, "/api-cpp/system/social/my-binds", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(SocialController::unbind, "/api-cpp/system/social/unbind/{type}", drogon::Delete, "JwtAuthFilter");
  // 客户端配置
  ADD_METHOD_TO(SocialController::clientList, "/api-cpp/system/social/client/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(SocialController::addClient, "/api-cpp/system/social/client", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(SocialController::updateClient, "/api-cpp/system/social/client", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(SocialController::deleteClient, "/api-cpp/system/social/client/{ids}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(SocialController::clientOne, "/api-cpp/system/social/client/{id}", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void authorizeUrl(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void login(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void bind(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void myBinds(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void unbind(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string type);
  void clientList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void addClient(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateClient(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void deleteClient(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string ids);
  void clientOne(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                 std::string id);
};
