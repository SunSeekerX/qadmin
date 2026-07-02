// UI 偏好控制器 — 路由对齐 NestJS sys_user.controller.ts 的 pref/pagination 端点，前缀 /api-cpp
// 登录即可访问（无细粒度权限，对齐 NestJS）；路径 /system/user/pref/pagination 比 user/{userId} 更深，不冲突
// GET：{pageSizes(配置挡位), pagination(用户偏好映射)}；PUT：保存某位置 pageSize

#pragma once

#include <drogon/HttpController.h>

class UiPrefController : public drogon::HttpController<UiPrefController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(UiPrefController::getPagination, "/api-cpp/system/user/pref/pagination", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(UiPrefController::setPagination, "/api-cpp/system/user/pref/pagination", drogon::Put, "JwtAuthFilter");
  METHOD_LIST_END

  void getPagination(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void setPagination(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
};
