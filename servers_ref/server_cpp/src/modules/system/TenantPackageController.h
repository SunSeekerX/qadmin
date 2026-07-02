// 租户套餐管理控制器 — 路由对齐 NestJS @Controller('system/tenant-package')，前缀 /api-cpp
// 平台级资源：全部端点要求系统租户(tenantId=0)，对齐 NestJS PlatformAdminGuard
// enabled-list 无细粒度权限串（仅平台超管+登录即可，下拉用）；固定路径(enabled-list/list)在 {id} 通配前声明
// 套餐编辑菜单变更 → TenantService.onPackageMenuChange 级联；删除 → TenantService.countByPackageId 校验

#pragma once

#include <drogon/HttpController.h>

class TenantPackageController : public drogon::HttpController<TenantPackageController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(TenantPackageController::enabledList, "/api-cpp/system/tenant-package/enabled-list", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(TenantPackageController::list, "/api-cpp/system/tenant-package/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(TenantPackageController::add, "/api-cpp/system/tenant-package", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(TenantPackageController::update, "/api-cpp/system/tenant-package", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(TenantPackageController::remove, "/api-cpp/system/tenant-package/{ids}", drogon::Delete,
                "JwtAuthFilter");
  ADD_METHOD_TO(TenantPackageController::one, "/api-cpp/system/tenant-package/{id}", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void enabledList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void list(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void add(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void update(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void remove(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string ids);
  void one(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
           std::string id);
};
