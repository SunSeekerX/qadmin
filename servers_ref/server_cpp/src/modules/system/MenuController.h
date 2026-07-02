// 菜单管理控制器 — 路由对齐 NestJS @Controller('system/menu')，前缀 /api-cpp
// 薄壳：JwtAuthFilter 守卫 → handler 入口 Authz::checkPermission 判权限 → 调 MenuService → 统一信封

#pragma once

#include <drogon/HttpController.h>

class MenuController : public drogon::HttpController<MenuController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(MenuController::add, "/api-cpp/system/menu", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(MenuController::list, "/api-cpp/system/menu/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(MenuController::treeselect, "/api-cpp/system/menu/treeselect", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(MenuController::roleMenuTreeselect, "/api-cpp/system/menu/roleMenuTreeselect/{roleId}", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(MenuController::outList, "/api-cpp/system/menu/list/exclude/{menuId}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(MenuController::update, "/api-cpp/system/menu", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(MenuController::remove, "/api-cpp/system/menu/{menuId}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(MenuController::one, "/api-cpp/system/menu/{menuId}", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void add(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void list(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void treeselect(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void roleMenuTreeselect(const drogon::HttpRequestPtr& req,
                          std::function<void(const drogon::HttpResponsePtr&)>&& callback, std::string roleId);
  void outList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
               std::string menuId);
  void update(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void remove(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string menuId);
  void one(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
           std::string menuId);
};
