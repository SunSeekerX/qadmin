// 部门管理控制器 — 路由对齐 NestJS @Controller('system/dept')，前缀 /api-cpp
// treeselect 端点接入数据权限（DataScope deptAlias=dept userAlias=user）

#pragma once

#include <drogon/HttpController.h>

class DeptController : public drogon::HttpController<DeptController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(DeptController::add, "/api-cpp/system/dept", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(DeptController::list, "/api-cpp/system/dept/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(DeptController::treeselect, "/api-cpp/system/dept/treeselect", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(DeptController::roleDeptTreeselect, "/api-cpp/system/dept/roleDeptTreeselect/{roleId}", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(DeptController::outList, "/api-cpp/system/dept/list/exclude/{deptId}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(DeptController::update, "/api-cpp/system/dept", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(DeptController::remove, "/api-cpp/system/dept/{deptId}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(DeptController::one, "/api-cpp/system/dept/{deptId}", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void add(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void list(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void treeselect(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void roleDeptTreeselect(const drogon::HttpRequestPtr& req,
                          std::function<void(const drogon::HttpResponsePtr&)>&& callback, std::string roleId);
  void outList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
               std::string deptId);
  void update(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void remove(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string deptId);
  void one(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
           std::string deptId);
};
