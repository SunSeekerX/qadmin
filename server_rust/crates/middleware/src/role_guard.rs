use axum::body::Body;
use axum::extract::State;
use axum::http::Request;
use axum::middleware::Next;
use axum::response::Response;

use qadmin_core::auth::{CurrentUser, Logical};
use qadmin_core::error::{AppError, IntoCacheError};
use qadmin_core::redis_keys;
use qadmin_infra::app_state::AppState;

use fred::prelude::*;

use crate::auth_cache::load_admin_permission_cache;

pub async fn role_guard_middleware(
  State(state): State<AppState>,
  req: Request<Body>,
  next: Next,
) -> Result<Response, AppError> {
  let meta = crate::resolve_route_meta(&req, &state.config.app.api_prefix);
  if meta.is_public {
    return Ok(next.run(req).await);
  }

  let Some(role_req) = &meta.required_roles else {
    return Ok(next.run(req).await);
  };

  let user = req
    .extensions()
    .get::<CurrentUser>()
    .ok_or_else(|| AppError::Unauthorized("未认证".into()))?;

  let key = redis_keys::admin_role_keys(user.user_id);
  let raw: Option<String> = state.redis.get(&key).await.cache_err()?;
  let role_keys: Vec<String> = if let Some(raw_str) = raw {
    serde_json::from_str(&raw_str)
      .map_err(|_| AppError::Unauthorized("登录状态已过期".into()))?
  } else {
    load_admin_permission_cache(&state, user.user_id)
      .await?
      .role_keys
  };

  // admin 角色直接放行
  if role_keys.iter().any(|r| r == "admin") {
    return Ok(next.run(req).await);
  }

  // *:*:* 超权也放行（god-mode 对角色校验一致，对齐 NestJS/Go guard）
  let perm_raw: Option<String> = state
    .redis
    .get(&redis_keys::admin_permissions(user.user_id))
    .await
    .cache_err()?;
  if let Some(raw) = perm_raw {
    if let Ok(perms) = serde_json::from_str::<Vec<String>>(&raw) {
      if perms.iter().any(|p| p == "*:*:*") {
        return Ok(next.run(req).await);
      }
    }
  }

  let matched = match role_req.logical {
    Logical::Or => role_req.roles.iter().any(|r| role_keys.contains(r)),
    Logical::And => role_req.roles.iter().all(|r| role_keys.contains(r)),
  };

  if !matched {
    return Err(AppError::Forbidden("暂无权限访问，请联系管理员".into()));
  }
  Ok(next.run(req).await)
}
