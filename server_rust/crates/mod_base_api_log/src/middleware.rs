use std::time::Instant;

use axum::body::Body;
use axum::extract::{Request, State};
use axum::middleware::Next;
use axum::response::Response;
use http_body_util::BodyExt;
use sea_orm::*;

use qadmin_core::auth::CurrentUser;
use qadmin_infra::app_state::AppState;

// API 访问日志记录中间件，对齐 NestJS ApiAccessLogInterceptor。
// 热路径：写入 fire-and-forget；API_ACCESS_LOG_ENABLE=false 关闭。
pub async fn api_access_log_middleware(State(state): State<AppState>, req: Request<Body>, next: Next) -> Response {
  if std::env::var("API_ACCESS_LOG_ENABLE").map(|v| v == "false").unwrap_or(false) {
    return next.run(req).await;
  }
  let method = req.method().to_string();
  let url = req.uri().path_and_query().map(|pq| pq.as_str().to_string()).unwrap_or_default();
  let ua = req.headers().get("user-agent").and_then(|v| v.to_str().ok()).unwrap_or("").to_string();
  let ip = extract_ip(&req);
  let user_id = req.extensions().get::<CurrentUser>().map(|u| u.user_id as i32).unwrap_or(0);
  let query = req.uri().query().unwrap_or("").to_string();

  let start = Instant::now();
  let response = next.run(req).await;
  let duration = start.elapsed().as_millis() as i32;
  let status = response.status().as_u16() as i32;

  // 截获响应体首段解析业务 code/msg
  let (parts, body) = response.into_parts();
  let bytes = body.collect().await.map(|b| b.to_bytes()).unwrap_or_default();
  let body_str = String::from_utf8_lossy(&bytes[..bytes.len().min(4096)]).into_owned();
  let (result_code, result_msg) = parse_envelope(&body_str);

  let db = state.db.clone();
  tokio::spawn(async move {
    let params = build_params(&query);
    let now = chrono::Utc::now().naive_utc();
    let sql = "INSERT INTO api_access_log (user_id, request_method, request_url, request_params, user_ip, user_agent, status, result_code, result_msg, duration, create_time) \
       VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)";
    let _ = db
      .execute_raw(Statement::from_sql_and_values(
        DatabaseBackend::MySql,
        sql,
        [
          user_id.into(),
          method.clone().into(),
          truncate(&url, 255).into(),
          truncate(&params, 60000).into(),
          ip.clone().into(),
          truncate(&ua, 512).into(),
          status.into(),
          result_code.into(),
          truncate(&result_msg, 512).into(),
          duration.into(),
          now.into(),
        ],
      ))
      .await;

    // 仅服务端异常（HTTP >= 500）记错误日志
    if status >= 500 {
      let esql = "INSERT INTO api_error_log (user_id, request_method, request_url, request_params, user_ip, user_agent, exception_name, exception_message, process_status, create_time) \
         VALUES (?, ?, ?, ?, ?, ?, 'Error', ?, '0', ?)";
      let _ = db
        .execute_raw(Statement::from_sql_and_values(
          DatabaseBackend::MySql,
          esql,
          [
            user_id.into(),
            method.into(),
            truncate(&url, 255).into(),
            truncate(&params, 60000).into(),
            ip.into(),
            truncate(&ua, 512).into(),
            truncate(&result_msg, 60000).into(),
            now.into(),
          ],
        ))
        .await;
    }
  });

  Response::from_parts(parts, Body::from(bytes))
}

fn extract_ip(req: &Request<Body>) -> String {
  if let Some(xff) = req.headers().get("x-forwarded-for").and_then(|v| v.to_str().ok()) {
    if let Some(first) = xff.split(',').next() {
      let t = first.trim();
      if !t.is_empty() {
        return t.to_string();
      }
    }
  }
  if let Some(real) = req.headers().get("x-real-ip").and_then(|v| v.to_str().ok()) {
    let t = real.trim();
    if !t.is_empty() {
      return t.to_string();
    }
  }
  req.extensions()
    .get::<axum::extract::ConnectInfo<std::net::SocketAddr>>()
    .map(|ci| ci.0.ip().to_string())
    .unwrap_or_default()
}

// 解析响应信封 {code, msg}；非 JSON 时 code=200
fn parse_envelope(body: &str) -> (i32, String) {
  match serde_json::from_str::<serde_json::Value>(body) {
    Ok(v) => {
      let code = v.get("code").and_then(|c| c.as_i64()).unwrap_or(200) as i32;
      let msg = v.get("msg").and_then(|m| m.as_str()).unwrap_or("").to_string();
      (if code == 0 { 200 } else { code }, msg)
    }
    Err(_) => (200, String::new()),
  }
}

fn build_params(query: &str) -> String {
  if query.is_empty() {
    return String::new();
  }
  serde_json::json!({ "query": query }).to_string()
}

fn truncate(s: &str, n: usize) -> String {
  if s.len() <= n {
    s.to_string()
  } else {
    s.chars().take(n).collect()
  }
}
