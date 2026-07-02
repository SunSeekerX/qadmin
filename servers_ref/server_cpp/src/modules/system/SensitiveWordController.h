// 敏感词控制器 — 路由对齐 NestJS @Controller('system/sensitive-word')，前缀 /api-cpp
// 固定路径(list/test)在 {id} 通配之前声明

#pragma once

#include <drogon/HttpController.h>

class SensitiveWordController : public drogon::HttpController<SensitiveWordController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(SensitiveWordController::list, "/api-cpp/system/sensitive-word/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(SensitiveWordController::test, "/api-cpp/system/sensitive-word/test", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(SensitiveWordController::add, "/api-cpp/system/sensitive-word", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(SensitiveWordController::update, "/api-cpp/system/sensitive-word", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(SensitiveWordController::remove, "/api-cpp/system/sensitive-word/{ids}", drogon::Delete,
                "JwtAuthFilter");
  ADD_METHOD_TO(SensitiveWordController::one, "/api-cpp/system/sensitive-word/{id}", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void list(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void test(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void add(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void update(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void remove(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string ids);
  void one(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
           std::string id);
};
