// 登录垂直切片控制器 — Drogon HttpController 宏注册路由
// 路由前缀写死 /api-cpp（对齐 /api-cs /api-py；改前缀见 README 已知缺口）
// 薄壳：解析入参 → 调 AuthService/CaptchaService → 统一信封返回

#pragma once

#include <drogon/HttpController.h>

class LoginController : public drogon::HttpController<LoginController> {
 public:
  METHOD_LIST_BEGIN
  // 公开端点（无 JWT 守卫）
  ADD_METHOD_TO(LoginController::captchaImage, "/api-cpp/captchaImage", drogon::Get);
  ADD_METHOD_TO(LoginController::checkCaptchaRequired, "/api-cpp/check-captcha-required", drogon::Get);
  ADD_METHOD_TO(LoginController::login, "/api-cpp/login", drogon::Post);
  ADD_METHOD_TO(LoginController::logout, "/api-cpp/logout", drogon::Post);
  // 受保护端点（JwtAuthFilter 守卫）
  ADD_METHOD_TO(LoginController::getInfo, "/api-cpp/getInfo", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(LoginController::sessionHeartbeat, "/api-cpp/session/heartbeat", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(LoginController::getRouters, "/api-cpp/getRouters", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void captchaImage(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void checkCaptchaRequired(const drogon::HttpRequestPtr& req,
                            std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void login(const drogon::HttpRequestPtr& req,
             std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void logout(const drogon::HttpRequestPtr& req,
              std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void sessionHeartbeat(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getInfo(const drogon::HttpRequestPtr& req,
               std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getRouters(const drogon::HttpRequestPtr& req,
                  std::function<void(const drogon::HttpResponsePtr&)>&& callback);
};
