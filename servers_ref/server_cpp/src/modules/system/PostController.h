// 岗位管理控制器 — 路由对齐 NestJS @Controller('system/post')，前缀 /api-cpp
// 固定路径(list/export)在 {postId} 通配之前声明

#pragma once

#include <drogon/HttpController.h>

class PostController : public drogon::HttpController<PostController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(PostController::list, "/api-cpp/system/post/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(PostController::exportExcel, "/api-cpp/system/post/export", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(PostController::add, "/api-cpp/system/post", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(PostController::update, "/api-cpp/system/post", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(PostController::remove, "/api-cpp/system/post/{postIds}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(PostController::one, "/api-cpp/system/post/{postId}", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void list(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void exportExcel(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void add(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void update(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void remove(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string postIds);
  void one(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
           std::string postId);
};
