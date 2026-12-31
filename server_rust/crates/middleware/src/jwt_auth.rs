use axum::body::Body;
use axum::extract::{MatchedPath, State};
use axum::http::{Request, header::AUTHORIZATION};
use axum::middleware::Next;
use axum::response::Response;
use fred::interfaces::LuaInterface;
use sea_orm::{DatabaseBackend, FromQueryResult, Statement};
use std::time::{Duration, SystemTime, UNIX_EPOCH};

use qadmin_core::auth::{AdminClaims, CurrentUser, RouteMetadata};
use qadmin_core::error::{AppError, IntoCacheError, IntoDatabaseError};
use qadmin_core::perm_registry;
use qadmin_core::redis_keys;
use qadmin_infra::app_state::AppState;

use fred::prelude::*;

#[derive(Clone, serde::Serialize)]
#[serde(rename_all = "camelCase")]
pub struct SessionTimes {
  idle_expire_at: u64,
  max_expire_at: u64,
  #[serde(skip)]
  idle: u64,
}

impl SessionTimes {
  pub fn touch_interval(&self) -> Duration {
    Duration::from_secs(if self.idle == 0 { 900 } else { (self.idle / 3).clamp(15, 900) })
  }

  pub fn remaining(&self) -> Duration {
    (UNIX_EPOCH + Duration::from_millis(self.max_expire_at))
      .duration_since(SystemTime::now()).unwrap_or_default()
  }
}

fn slide_target(ttl: i64, idle: u64, remaining: u64) -> Option<u64> {
  let target = idle.min(remaining);
  let step = if idle <= 60 { (idle / 4).max(1) } else { (idle / 24).clamp(30, 3600) };
  (ttl > 0 && target > ttl as u64 && idle - ttl as u64 >= step).then_some(target)
}

// 重验原凭据和密码版本，登出、强退或被新登录替代后不可复活。
const SLIDE_SESSION: &str = r#"
if redis.call('GET', KEYS[1]) ~= ARGV[1] or redis.call('GET', KEYS[2]) ~= ARGV[2] then return -2 end
local ttl = redis.call('TTL', KEYS[1])
local target = tonumber(ARGV[3])
if ttl <= 0 or ttl >= target then return ttl end
redis.call('EXPIRE', KEYS[1], target)
redis.call('EXPIRE', KEYS[3], target)
for i = 4, #KEYS do
  local current = redis.call('TTL', KEYS[i])
  if current >= 0 and current < target then redis.call('EXPIRE', KEYS[i], target) end
end
return target
"#;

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
  let (user, times) = validate_session(&state, token, true).await?;
  if let Some(identity)=req.extensions().get::<qadmin_core::auth::RequestIdentity>(){identity.0.store(user.user_id,std::sync::atomic::Ordering::Relaxed);}
  req.extensions_mut().insert(user);
  req.extensions_mut().insert(times);
  Ok(next.run(req).await)
}

// HTTP 与 WebSocket 共用相同的状态化会话校验；推送前重验可撤销既有连接。
pub async fn validate_session(
  state: &AppState, token: &str, allow_slide: bool,
) -> Result<(CurrentUser, SessionTimes), AppError> {
  // 解码 JWT
  let key = jsonwebtoken::DecodingKey::from_secret(state.config.jwt.secret.as_bytes())
    .map_err(|e| AppError::Internal(format!("JWT 密钥无效: {e}")))?;
  let validation = jsonwebtoken::Validation::default();
  let claims = jsonwebtoken::decode::<AdminClaims>(token, &key, &validation)
    .map_err(|_| AppError::Unauthorized("登录状态已过期".into()))?
    .claims;

  let expired = || AppError::Unauthorized("登录状态已过期".into());
  let uid = claims.user_id;
  let sid = claims.sid.as_deref().unwrap_or_default();
  if claims.exp <= jsonwebtoken::get_current_timestamp() || (claims.idle > 0 && sid.is_empty()) {
    return Err(expired());
  }

  // 仅旧 JWT 可从旧多会话 Set 放行，独立键过期后不回退。
  let token_key = redis_keys::admin_token(uid);
  let pv_key = redis_keys::admin_version(uid);
  let pipe = state.redis.next().pipeline();
  pipe.get::<(), _>(&pv_key).await.cache_err()?;
  pipe.get::<(), _>(&token_key).await.cache_err()?;
  pipe.ttl::<(), _>(&token_key).await.cache_err()?;
  let (stored_pv, matched_key, mut ttl) = if claims.idle > 0 {
    let session_key = redis_keys::admin_session_token(uid, sid);
    pipe.get::<(), _>(&session_key).await.cache_err()?;
    pipe.ttl::<(), _>(&session_key).await.cache_err()?;
    let (pv, single, ttl, multi, multi_ttl) = pipe
      .all::<(Option<i32>, Option<String>, i64, Option<String>, i64)>().await.cache_err()?;
    if single.as_deref() == Some(token) {
      (pv, token_key, ttl)
    } else if multi.as_deref() == Some(token) {
      (pv, session_key, multi_ttl)
    } else {
      return Err(expired());
    }
  } else {
    let tokens_key = redis_keys::admin_tokens(uid);
    pipe.sismember::<(), _, _>(&tokens_key, token).await.cache_err()?;
    pipe.ttl::<(), _>(&tokens_key).await.cache_err()?;
    let (pv, single, ttl, member, set_ttl) = pipe
      .all::<(Option<i32>, Option<String>, i64, bool, i64)>().await.cache_err()?;
    if single.as_deref() == Some(token) {
      (pv, token_key, ttl)
    } else if member {
      (pv, tokens_key, set_ttl)
    } else {
      return Err(expired());
    }
  };
  if stored_pv != Some(claims.pv) {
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

  let now = jsonwebtoken::get_current_timestamp();
  if now >= claims.exp || ttl == -2 {
    return Err(expired());
  }
  if allow_slide && let Some(target) = slide_target(ttl, claims.idle, claims.exp - now) {
    let mut keys = vec![matched_key, pv_key, redis_keys::admin_online_session(uid, sid)];
    keys.extend(redis_keys::admin_cache_keys(uid));
    ttl = state.redis.eval(SLIDE_SESSION, keys, &[token, &claims.pv.to_string(), &target.to_string()])
      .await.cache_err()?;
    if ttl < 0 {
      return Err(expired());
    }
  }
  let expires = if ttl < 0 { claims.exp } else { (now + ttl as u64).min(claims.exp) };
  Ok((
    CurrentUser { user_id: uid, tenant_id: claims.tenant_id },
    SessionTimes { idle_expire_at: expires * 1000, max_expire_at: claims.exp * 1000, idle: claims.idle },
  ))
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

#[cfg(test)]
mod tests {
  use super::*;
  use serde_json::json;

  #[test]
  fn idle_window_never_revives_or_shortens_and_stops_at_the_cap() {
    assert_eq!(slide_target(-2, 600, 1800), None);
    assert_eq!(slide_target(0, 600, 1800), None);
    assert_eq!(slide_target(604800 - 3599, 604800, 2592000), None);
    assert_eq!(slide_target(604800 - 3600, 604800, 2592000), Some(604800));
    assert_eq!(slide_target(400, 600, 450), Some(450));
    assert_eq!(slide_target(400, 600, 390), None);
    assert_eq!(slide_target(45, 60, 1800), Some(60));
  }

  #[test]
  fn legacy_tokens_keep_their_expiry_without_sliding() {
    let claims: AdminClaims = serde_json::from_value(json!({"userId": 3, "pv": 7, "exp": 1800})).unwrap();
    assert_eq!(slide_target(60, claims.idle, claims.exp), None);
    assert_eq!(claims.sat, 0);
  }

  #[test]
  fn stream_interval_and_heartbeat_contract() {
    let mut times = SessionTimes { idle: 600, idle_expire_at: 600000, max_expire_at: 1800000 };
    assert_eq!(times.touch_interval().as_secs(), 200);
    assert_eq!(serde_json::to_value(&times).unwrap(), json!({"idleExpireAt": 600000, "maxExpireAt": 1800000}));
    times.idle = 604800;
    assert_eq!(times.touch_interval().as_secs(), 900);
    times.idle = 30;
    assert_eq!(times.touch_interval().as_secs(), 15);
  }
}
