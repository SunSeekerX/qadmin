// 邮件控制器 — 路由对齐 NestJS @Controller('system/mail')，前缀 /api-cpp
// 固定路径(account/list, account/enabled-list 等)在 {id} 通配之前声明

#pragma once

#include <drogon/HttpController.h>

class MailController : public drogon::HttpController<MailController> {
 public:
  METHOD_LIST_BEGIN
  // 账号
  ADD_METHOD_TO(MailController::accountList, "/api-cpp/system/mail/account/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(MailController::accountEnabledList, "/api-cpp/system/mail/account/enabled-list", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(MailController::addAccount, "/api-cpp/system/mail/account", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(MailController::updateAccount, "/api-cpp/system/mail/account", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(MailController::deleteAccount, "/api-cpp/system/mail/account/{ids}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(MailController::accountOne, "/api-cpp/system/mail/account/{id}", drogon::Get, "JwtAuthFilter");
  // 模板
  ADD_METHOD_TO(MailController::templateList, "/api-cpp/system/mail/template/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(MailController::addTemplate, "/api-cpp/system/mail/template", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(MailController::updateTemplate, "/api-cpp/system/mail/template", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(MailController::deleteTemplate, "/api-cpp/system/mail/template/{ids}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(MailController::templateOne, "/api-cpp/system/mail/template/{id}", drogon::Get, "JwtAuthFilter");
  // 日志 / 发送
  ADD_METHOD_TO(MailController::logList, "/api-cpp/system/mail/log/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(MailController::sendTest, "/api-cpp/system/mail/send-test", drogon::Post, "JwtAuthFilter");
  METHOD_LIST_END

  void accountList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void accountEnabledList(const drogon::HttpRequestPtr& req,
                          std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void addAccount(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateAccount(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void deleteAccount(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string ids);
  void accountOne(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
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
