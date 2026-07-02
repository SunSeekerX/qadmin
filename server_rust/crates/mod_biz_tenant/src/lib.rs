pub mod entities;
pub mod middleware;
pub mod package_service;
pub mod tenant_context;
pub mod tenant_dto;
pub mod tenant_handler;
pub mod tenant_service;

use axum::middleware::from_fn;
use axum::routing::{delete, get, post, put};
use axum::{Extension, Router};

use qadmin_core::auth::{perm, RouteMetadata};
use qadmin_infra::app_state::AppState;

// 公开路由：登录页下拉/定位（对齐 NestJS @Public()）
pub fn public_routes(state: AppState) -> Router {
  Router::new()
    .route("/system/tenant/simple-list", get(tenant_handler::simple_list))
    .route("/system/tenant/get-id-by-website", get(tenant_handler::get_id_by_website))
    .route("/system/tenant/get-id-by-name", get(tenant_handler::get_id_by_name))
    // 自助注册（公开 + 图形验证码防滥用，全局限流兜底）
    .route("/system/tenant/register", post(tenant_handler::register))
    .with_state(state)
}

// 认证路由：租户/套餐管理。整组平台超管 + @TenantIgnore（platform_admin_middleware 内置 set_ignore）
// 权限字符 system:tenant:*；NestJS 控制器整类 @TenantIgnore + PlatformAdminGuard
pub fn routes(state: AppState) -> Router {
  let q = || Extension(RouteMetadata { required_perms: Some(perm("system:tenant:query")), ..Default::default() });
  let a = || Extension(RouteMetadata { required_perms: Some(perm("system:tenant:add")), ..Default::default() });
  let e = || Extension(RouteMetadata { required_perms: Some(perm("system:tenant:edit")), ..Default::default() });
  let r = || Extension(RouteMetadata { required_perms: Some(perm("system:tenant:remove")), ..Default::default() });

  let tenant_routes = Router::new()
    .merge(Router::new().route("/system/tenant/list", get(tenant_handler::list)).route_layer(q()))
    .merge(Router::new().route("/system/tenant/{id}", get(tenant_handler::get)).route_layer(q()))
    .merge(Router::new().route("/system/tenant", post(tenant_handler::add)).route_layer(a()))
    .merge(Router::new().route("/system/tenant", put(tenant_handler::update)).route_layer(e()))
    .merge(Router::new().route("/system/tenant/{id}", delete(tenant_handler::remove)).route_layer(r()));

  let package_routes = Router::new()
    .merge(Router::new().route("/system/tenant-package/enabled-list", get(tenant_handler::package_enabled_list)))
    .merge(Router::new().route("/system/tenant-package/list", get(tenant_handler::package_list)).route_layer(q()))
    .merge(Router::new().route("/system/tenant-package/{id}", get(tenant_handler::package_get)).route_layer(q()))
    .merge(Router::new().route("/system/tenant-package", post(tenant_handler::package_add)).route_layer(a()))
    .merge(Router::new().route("/system/tenant-package", put(tenant_handler::package_update)).route_layer(e()))
    .merge(Router::new().route("/system/tenant-package/{id}", delete(tenant_handler::package_remove)).route_layer(r()));

  tenant_routes
    .merge(package_routes)
    // 平台超管校验 + 忽略租户过滤（整组）
    .layer(from_fn(middleware::platform_admin_middleware))
    .with_state(state)
}
