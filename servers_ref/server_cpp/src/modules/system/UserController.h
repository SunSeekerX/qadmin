// 用户管理控制器 — 路由对齐 NestJS @Controller('system/user')，前缀 /api-cpp
// list/export 接入数据权限（DataScope userAlias=user2）

#pragma once

#include <drogon/HttpController.h>

class UserController : public drogon::HttpController<UserController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(UserController::list, "/api-cpp/system/user/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(UserController::exportExcel, "/api-cpp/system/user/export", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(UserController::importTemplate, "/api-cpp/system/user/importTemplate", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(UserController::importData, "/api-cpp/system/user/importData", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(UserController::getPostAndRole, "/api-cpp/system/user", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(UserController::authRole, "/api-cpp/system/user/authRole/{userId}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(UserController::updateAuthRole, "/api-cpp/system/user/authRole", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(UserController::resetPwd, "/api-cpp/system/user/resetPwd", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(UserController::changeStatus, "/api-cpp/system/user/changeStatus", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(UserController::add, "/api-cpp/system/user", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(UserController::update, "/api-cpp/system/user", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(UserController::remove, "/api-cpp/system/user/{userIds}", drogon::Delete, "JwtAuthFilter");
  // 个人中心（静态段必须在 /{userId} 通配前声明，否则 'profile' 被当 userId 吞掉）
  ADD_METHOD_TO(UserController::getProfile, "/api-cpp/system/user/profile", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(UserController::updateProfile, "/api-cpp/system/user/profile", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(UserController::updateSelfPwd, "/api-cpp/system/user/profile/updatePwd", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(UserController::uploadAvatar, "/api-cpp/system/user/profile/avatar", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(UserController::one, "/api-cpp/system/user/{userId}", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void list(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void exportExcel(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void importTemplate(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void importData(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getPostAndRole(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void authRole(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                std::string userId);
  void updateAuthRole(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void resetPwd(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void changeStatus(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void add(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void update(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void remove(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string userIds);
  // 个人中心
  void getProfile(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateProfile(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateSelfPwd(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void uploadAvatar(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void one(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
           std::string userId);
};
