use axum::body::Body;
use axum::extract::Request;
use axum::http::StatusCode;
use axum::middleware::Next;
use axum::response::{IntoResponse, Response};
use axum::Extension;
use serde_json::json;

use qadmin_core::auth::CurrentUser;
use qadmin_infra::app_state::AppState;

use crate::tenant_context;
use crate::tenant_service::TenantService;

// 租户上下文中间件，对齐 NestJS TenantMiddleware。置于业务路由前（最外层包裹）。
// 多租户关闭：落系统租户 0 + ignore；开启：从 header tenant-id 取号（缺失留待 Guard 回填）
pub async fn tenant_context_middleware(req: Request<Body>, next: Next) -> Response {
  if !tenant_context::is_enabled() {
    return tenant_context::run_with_store(Some(0), true, next.run(req)).await;
  }
  let header_tid = req
    .headers()
    .get("tenant-id")
    .and_then(|v| v.to_str().ok())
    .and_then(|s| s.parse::<i32>().ok());
  tenant_context::run_with_store(header_tid, false, next.run(req)).await
}

// 租户安全 Guard 中间件，对齐 NestJS TenantSecurityGuard。放在 jwt_auth 之后（需 CurrentUser）。
// 1. 平台超管(0)：可跨租户，header 指定则校验目标租户合法
// 2. 普通租户：header 缺失用 JWT 回填；不一致 → 403；并校验本租户合法
pub async fn tenant_security_middleware(
  axum::extract::State(state): axum::extract::State<AppState>,
  req: Request<Body>,
  next: Next,
) -> Response {
  if !tenant_context::is_enabled() {
    return next.run(req).await;
  }
  let jwt_tenant_id = req
    .extensions()
    .get::<CurrentUser>()
    .map(|u| u.tenant_id);
  let Some(jwt_tenant_id) = jwt_tenant_id else {
    return next.run(req).await; // 未登录场景由 jwt_auth 处理
  };
  let header_tid = tenant_context::get_tenant_id();

  if jwt_tenant_id == 0 {
    // 平台超管：可跨租户
    match header_tid {
      None => tenant_context::set_tenant_id(0),
      Some(0) => {}
      Some(tid) => {
        if let Err(e) = TenantService::valid_tenant(&state, tid).await {
          return e.into_response();
        }
      }
    }
    return next.run(req).await;
  }

  // 普通租户用户
  match header_tid {
    None => tenant_context::set_tenant_id(jwt_tenant_id),
    Some(tid) if tid != jwt_tenant_id => {
      return forbidden("无权访问该租户的数据");
    }
    _ => {}
  }
  if let Err(e) = TenantService::valid_tenant(&state, jwt_tenant_id).await {
    return e.into_response();
  }
  next.run(req).await
}

// 平台超管 Guard 中间件，对齐 NestJS PlatformAdminGuard。仅系统租户(0)可访问。
pub async fn platform_admin_middleware(
  Extension(user): Extension<CurrentUser>,
  req: Request<Body>,
  next: Next,
) -> Response {
  if user.tenant_id != 0 {
    return forbidden("仅平台超级管理员可操作");
  }
  // 租户/套餐自身管理接口忽略租户过滤（@TenantIgnore）
  tenant_context::set_ignore(true);
  next.run(req).await
}

fn forbidden(msg: &str) -> Response {
  (
    StatusCode::FORBIDDEN,
    axum::Json(json!({ "code": 403, "msg": msg })),
  )
    .into_response()
}
