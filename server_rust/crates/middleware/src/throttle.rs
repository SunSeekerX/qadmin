use axum::body::Body;
use axum::extract::{ConnectInfo, State};
use axum::http::Request;
use axum::middleware::Next;
use axum::response::Response;

use qadmin_core::error::{AppError, IntoCacheError};
use qadmin_core::redis_keys;
use qadmin_infra::app_state::AppState;

use fred::prelude::*;
use std::net::SocketAddr;

const THROTTLE_LIMIT: i64 = 120; // 60 秒内最多 120 请求

pub async fn throttle_middleware(
  State(state): State<AppState>,
  req: Request<Body>,
  next: Next,
) -> Result<Response, AppError> {
  if state.config.is_dev() {
    return Ok(next.run(req).await);
  }

  let ip = req
    .extensions()
    .get::<ConnectInfo<SocketAddr>>()
    .map(|ci| ci.0.ip().to_string())
    .unwrap_or_else(|| "unknown".to_string());

  let key = redis_keys::admin_throttle(&ip);
  let count: i64 = state.redis.incr(&key).await.cache_err()?;

  if count == 1 {
    let _: () = state
      .redis
      .expire(&key, redis_keys::TTL_THROTTLE as i64, None)
      .await
      .cache_err()?;
  }

  if count > THROTTLE_LIMIT {
    return Err(AppError::BadRequest("请求过于频繁，请稍后重试".into()));
  }

  Ok(next.run(req).await)
}
