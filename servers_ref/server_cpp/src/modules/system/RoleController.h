// 角色管理控制器 — 路由对齐 NestJS @Controller('system/role')，前缀 /api-cpp
// authUser 分配/取消复用 UserService.list（按角色正/反向过滤）
// 固定路径在 {roleId} 通配之前声明，避免误匹配

#pragma once

#include <drogon/HttpController.h>

class RoleController : public drogon::HttpController<RoleController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(RoleController::list, "/api-cpp/system/role/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(RoleController::exportExcel, "/api-cpp/system/role/export", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(RoleController::dataScope, "/api-cpp/system/role/dataScope", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(RoleController::changeStatus, "/api-cpp/system/role/changeStatus", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(RoleController::allocatedList, "/api-cpp/system/role/authUser/allocatedList", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(RoleController::unallocatedList, "/api-cpp/system/role/authUser/unallocatedList", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(RoleController::cancel, "/api-cpp/system/role/authUser/cancel", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(RoleController::cancelAll, "/api-cpp/system/role/authUser/cancelAll", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(RoleController::selectAll, "/api-cpp/system/role/authUser/selectAll", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(RoleController::add, "/api-cpp/system/role", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(RoleController::update, "/api-cpp/system/role", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(RoleController::remove, "/api-cpp/system/role/{roleIds}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(RoleController::one, "/api-cpp/system/role/{roleId}", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void list(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void exportExcel(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void dataScope(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void changeStatus(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void allocatedList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void unallocatedList(const drogon::HttpRequestPtr& req,
                       std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void cancel(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void cancelAll(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void selectAll(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void add(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void update(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void remove(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string roleIds);
  void one(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
           std::string roleId);
};
