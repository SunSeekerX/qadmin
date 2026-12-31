use axum::body::Body;
use axum::extract::State;
use axum::http::{Method, Request};
use axum::middleware::Next;
use axum::response::Response;

use qadmin_core::error::AppError;
use qadmin_infra::app_state::AppState;

const DEMO_WHITELIST: &[&str] = &["/login", "/logout", "/captchaImage", "/session/heartbeat"];

pub async fn demo_guard_middleware(
  State(state): State<AppState>,
  req: Request<Body>,
  next: Next,
) -> Result<Response, AppError> {
  if !state.config.app.is_demo_env {
    return Ok(next.run(req).await);
  }

  if req.method() == Method::GET {
    return Ok(next.run(req).await);
  }

  let path = req.uri().path();
  if DEMO_WHITELIST.iter().any(|w| path.ends_with(w)) {
    return Ok(next.run(req).await);
  }

  Err(AppError::BadRequest("演示环境，不允许操作".into()))
}
