// 租户管理控制器 — 路由对齐 NestJS @Controller('system/tenant')，前缀 /api-cpp
// 平台级资源：受保护端点除权限串外，还要求系统租户(tenantId=0)，对齐 NestJS PlatformAdminGuard
// 公开端点(simple-list/get-id-by-website/get-id-by-name/register)无 JWT 守卫，须在 {id} 通配前声明
// register：图形验证码门控 + 系统配置开关(tenant_register_enabled/tenant_register_package_id)

#pragma once

#include <drogon/HttpController.h>

class TenantController : public drogon::HttpController<TenantController> {
 public:
  METHOD_LIST_BEGIN
  // 公开端点（无 JWT 守卫）
  ADD_METHOD_TO(TenantController::simpleList, "/api-cpp/system/tenant/simple-list", drogon::Get);
  ADD_METHOD_TO(TenantController::getIdByWebsite, "/api-cpp/system/tenant/get-id-by-website", drogon::Get);
  ADD_METHOD_TO(TenantController::getIdByName, "/api-cpp/system/tenant/get-id-by-name", drogon::Get);
  ADD_METHOD_TO(TenantController::registerTenant, "/api-cpp/system/tenant/register", drogon::Post);
  // 受保护端点（JwtAuthFilter + 平台超管校验）
  ADD_METHOD_TO(TenantController::list, "/api-cpp/system/tenant/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(TenantController::add, "/api-cpp/system/tenant", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(TenantController::update, "/api-cpp/system/tenant", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(TenantController::remove, "/api-cpp/system/tenant/{ids}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(TenantController::one, "/api-cpp/system/tenant/{id}", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void simpleList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getIdByWebsite(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getIdByName(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void registerTenant(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void list(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void add(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void update(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void remove(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string ids);
  void one(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
           std::string id);
};
