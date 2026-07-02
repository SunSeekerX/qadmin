// 站内信控制器 — 路由对齐 NestJS @Controller('system/notify')，前缀 /api-cpp
// 固定路径在 {id}/{ids} 通配之前声明；我的消息接口仅需登录（无权限串）

#pragma once

#include <drogon/HttpController.h>

class NotifyController : public drogon::HttpController<NotifyController> {
 public:
  METHOD_LIST_BEGIN
  // 模板管理
  ADD_METHOD_TO(NotifyController::templateList, "/api-cpp/system/notify/template/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(NotifyController::addTemplate, "/api-cpp/system/notify/template", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(NotifyController::updateTemplate, "/api-cpp/system/notify/template", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(NotifyController::deleteTemplate, "/api-cpp/system/notify/template/{ids}", drogon::Delete,
                "JwtAuthFilter");
  ADD_METHOD_TO(NotifyController::templateOne, "/api-cpp/system/notify/template/{id}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(NotifyController::sendTest, "/api-cpp/system/notify/send-test", drogon::Post, "JwtAuthFilter");
  // 我的消息
  ADD_METHOD_TO(NotifyController::myList, "/api-cpp/system/notify/message/my-list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(NotifyController::unreadCount, "/api-cpp/system/notify/message/unread-count", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(NotifyController::read, "/api-cpp/system/notify/message/read", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(NotifyController::readAll, "/api-cpp/system/notify/message/read-all", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(NotifyController::deleteMessage, "/api-cpp/system/notify/message/{ids}", drogon::Delete,
                "JwtAuthFilter");
  METHOD_LIST_END

  void templateList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void addTemplate(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateTemplate(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void deleteTemplate(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                      std::string ids);
  void templateOne(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                   std::string id);
  void sendTest(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void myList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void unreadCount(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void read(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void readAll(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void deleteMessage(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string ids);
};
