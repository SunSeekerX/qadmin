use axum::body::Body;
use axum::extract::{MatchedPath, State};
use axum::http::{Request, header::AUTHORIZATION};
use axum::middleware::Next;
use axum::response::Response;
use sea_orm::{DatabaseBackend, FromQueryResult, Statement};

use qadmin_core::auth::{AdminClaims, CurrentUser, RouteMetadata};
use qadmin_core::error::{AppError, IntoCacheError, IntoDatabaseError};
use qadmin_core::perm_registry;
use qadmin_core::redis_keys;
use qadmin_infra::app_state::AppState;

use fred::prelude::*;

// 鉴权回源行（对齐 NestJS findAuthRow）
#[derive(Debug, FromQueryResult)]
struct AuthRow {
  del_flag: String,
  status: String,
  tenant_id: i32,
}

pub async fn jwt_auth_middleware(
  State(state): State<AppState>,
  mut req: Request<Body>,
  next: Next,
) -> Result<Response, AppError> {
  // 优先读 per-route Extension，读不到则从全局 registry 按 MatchedPath 查找
  let meta = req
    .extensions()
    .get::<RouteMetadata>()
    .cloned()
    .unwrap_or_else(|| {
      let method = req.method().as_str();
      let matched = req.extensions().get::<MatchedPath>().map(|p| p.as_str()).unwrap_or("");
      let path = matched.strip_prefix("/api").unwrap_or(matched);
      perm_registry::lookup(&perm_registry::make_key(method, path)).unwrap_or_default()
    });

  // @Public 跳过
  if meta.is_public {
    return Ok(next.run(req).await);
  }

  // Admin 认证链路
  let token = extract_bearer_token(&req)?;
  let user = validate_session(&state, token).await?;
  if let Some(identity)=req.extensions().get::<qadmin_core::auth::RequestIdentity>(){identity.0.store(user.user_id,std::sync::atomic::Ordering::Relaxed);}
  req.extensions_mut().insert(user);
  Ok(next.run(req).await)
}

// HTTP 与 WebSocket 共用相同的状态化会话校验；推送前重验可撤销既有连接。
pub async fn validate_session(state: &AppState, token: &str) -> Result<CurrentUser, AppError> {
  // 解码 JWT
  let key = jsonwebtoken::DecodingKey::from_secret(state.config.jwt.secret.as_bytes());
  let validation = jsonwebtoken::Validation::default();
  let claims = jsonwebtoken::decode::<AdminClaims>(token, &key, &validation)
    .map_err(|_| AppError::Unauthorized("登录状态已过期".into()))?
    .claims;

  // 校验 Redis 中的 token（多会话优先）
  let tokens_key = redis_keys::admin_tokens(claims.user_id);
  let exists_in_set: bool = state
    .redis
    .sismember(&tokens_key, token)
    .await
    .cache_err()?;
  if !exists_in_set {
    let token_key = redis_keys::admin_token(claims.user_id);
    let stored: Option<String> = state.redis.get(&token_key).await.cache_err()?;
    if stored.as_deref() != Some(token) {
      return Err(AppError::Unauthorized("登录状态已过期".into()));
    }
  }

  // 校验密码版本号
  let pv_key = redis_keys::admin_version(claims.user_id);
  let stored_pv: Option<i32> = state.redis.get(&pv_key).await.cache_err()?;
  let Some(spv) = stored_pv else {
    return Err(AppError::Unauthorized("登录状态已过期".into()));
  };
  if spv != claims.pv {
    return Err(AppError::Unauthorized(
      "用户信息已被修改，请重新登录".into(),
    ));
  }

  // DB 回源校验（对齐 NestJS validateToken.findAuthRow）：
  // 1. 用户存在、未删除、未停用（防被禁用/删除用户的旧 token 继续访问）
  // 2. JWT 里的租户号与 DB 真实租户一致（防伪造/迁移租户后的旧令牌）
  let auth_row = AuthRow::find_by_statement(Statement::from_sql_and_values(
    DatabaseBackend::MySql,
    "SELECT del_flag, status, tenant_id FROM sys_user WHERE user_id = ? LIMIT 1",
    [sea_orm::Value::BigInt(Some(claims.user_id))],
  ))
  .one(&state.db_admin)
  .await
  .db_err()?;
  let Some(auth_row) = auth_row.filter(|row| row.del_flag == "0") else {
    return Err(AppError::Unauthorized("用户不存在".into()));
  };
  if auth_row.status != "0" {
    return Err(AppError::Unauthorized("用户已停用".into()));
  }
  if auth_row.tenant_id != claims.tenant_id {
    return Err(AppError::Unauthorized("租户信息已变更，请重新登录".into()));
  }

  Ok(CurrentUser {
    user_id: claims.user_id,
    tenant_id: claims.tenant_id,
  })
}

// 提取 Bearer token
fn extract_bearer_token<'a>(req: &'a Request<Body>) -> Result<&'a str, AppError> {
  req
    .headers()
    .get(AUTHORIZATION)
    .and_then(|v| v.to_str().ok())
    .and_then(|v| v.strip_prefix("Bearer "))
    .ok_or_else(|| AppError::Unauthorized("登录状态已过期".into()))
}
