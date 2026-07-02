// 随言控制器 — 路由对齐 NestJS @Controller('isay')，前缀 /api-cpp
// /isay/public 公开（无 JwtAuthFilter）；其余需登录。固定段 public/list 在 {id} 通配前声明

#pragma once

#include <drogon/HttpController.h>

class IsayController : public drogon::HttpController<IsayController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(IsayController::publicList, "/api-cpp/isay/public", drogon::Get);
  ADD_METHOD_TO(IsayController::list, "/api-cpp/isay/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(IsayController::add, "/api-cpp/isay", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(IsayController::update, "/api-cpp/isay", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(IsayController::remove, "/api-cpp/isay/{ids}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(IsayController::one, "/api-cpp/isay/{id}", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void add(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void publicList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void list(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void one(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
           std::string id);
  void update(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void remove(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string ids);
};
