// 通知公告控制器 — 路由对齐 NestJS @Controller('system/notice')，前缀 /api-cpp
// 固定路径(list)在 {noticeId} 通配之前声明

#pragma once

#include <drogon/HttpController.h>

class NoticeController : public drogon::HttpController<NoticeController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(NoticeController::list, "/api-cpp/system/notice/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(NoticeController::add, "/api-cpp/system/notice", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(NoticeController::update, "/api-cpp/system/notice", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(NoticeController::remove, "/api-cpp/system/notice/{noticeIds}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(NoticeController::one, "/api-cpp/system/notice/{noticeId}", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void list(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void add(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void update(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void remove(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string noticeIds);
  void one(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
           std::string noticeId);
};
