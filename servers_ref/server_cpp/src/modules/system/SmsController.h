// 短信控制器 — 路由对齐 NestJS @Controller('system/sms')，前缀 /api-cpp
// 固定路径(channel/list, channel/enabled-list 等)在 {id} 通配之前声明

#pragma once

#include <drogon/HttpController.h>

class SmsController : public drogon::HttpController<SmsController> {
 public:
  METHOD_LIST_BEGIN
  // 渠道
  ADD_METHOD_TO(SmsController::channelList, "/api-cpp/system/sms/channel/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(SmsController::channelEnabledList, "/api-cpp/system/sms/channel/enabled-list", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(SmsController::addChannel, "/api-cpp/system/sms/channel", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(SmsController::updateChannel, "/api-cpp/system/sms/channel", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(SmsController::deleteChannel, "/api-cpp/system/sms/channel/{ids}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(SmsController::channelOne, "/api-cpp/system/sms/channel/{id}", drogon::Get, "JwtAuthFilter");
  // 模板
  ADD_METHOD_TO(SmsController::templateList, "/api-cpp/system/sms/template/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(SmsController::addTemplate, "/api-cpp/system/sms/template", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(SmsController::updateTemplate, "/api-cpp/system/sms/template", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(SmsController::deleteTemplate, "/api-cpp/system/sms/template/{ids}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(SmsController::templateOne, "/api-cpp/system/sms/template/{id}", drogon::Get, "JwtAuthFilter");
  // 日志 / 发送
  ADD_METHOD_TO(SmsController::logList, "/api-cpp/system/sms/log/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(SmsController::sendTest, "/api-cpp/system/sms/send-test", drogon::Post, "JwtAuthFilter");
  METHOD_LIST_END

  void channelList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void channelEnabledList(const drogon::HttpRequestPtr& req,
                          std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void addChannel(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateChannel(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void deleteChannel(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string ids);
  void channelOne(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                  std::string id);
  void templateList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void addTemplate(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateTemplate(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void deleteTemplate(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                      std::string ids);
  void templateOne(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                   std::string id);
  void logList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void sendTest(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
};
