use axum::body::Body;
use axum::extract::ConnectInfo;
use axum::http::Request;
use axum::middleware::Next;
use axum::response::Response;
use axum::extract::MatchedPath;

use std::net::SocketAddr;
use std::time::Instant;

use qadmin_core::colors;
use qadmin_core::response::SuccessMarker;

use crate::request_monitor::{ApiRequestRecord, record_api_request};

pub async fn request_log_middleware(req: Request<Body>, next: Next) -> Response {
  let method = req.method().clone();
  let method_str = method.as_str();
  let matched_path = req
    .extensions()
    .get::<MatchedPath>()
    .map(MatchedPath::as_str)
    .map(|value| value.to_string());
  let uri_path = req.uri().path().to_string();
  let full_path = req.uri().path_and_query()
    .map(|pq| pq.as_str().to_string())
    .unwrap_or_else(|| uri_path.clone());
  let ip = req
    .extensions()
    .get::<ConnectInfo<SocketAddr>>()
    .map(|ci| ci.0.ip().to_string())
    .unwrap_or_else(|| "-".to_string());

  let start = Instant::now();
  let mut response = next.run(req).await;
  let elapsed = start.elapsed().as_millis() as u64;

  // NestJS 兼容：POST 请求成功时返回 HTTP 201
  if method == axum::http::Method::POST && response.status() == axum::http::StatusCode::OK {
    if response.extensions().get::<SuccessMarker>().is_some() {
      *response.status_mut() = axum::http::StatusCode::CREATED;
    }
  }

  let status = response.status().as_u16();

  record_api_request(ApiRequestRecord {
    timestamp: chrono::Utc::now().timestamp_millis(),
    method: method_str.to_string(),
    path: matched_path.unwrap_or_else(|| uri_path.clone()),
    status_code: status,
    duration: elapsed,
    ip: ip.clone(),
  });

  let sc = colors::color_status(status);
  let mc = colors::color_method(method_str);
  let dc = colors::color_duration(elapsed);
  let r = colors::reset_if_color();

  if status >= 500 {
    tracing::error!("{sc}{status}{r} | {mc}{method}{r} {full_path} | {dc}{elapsed}ms{r} | {ip}");
  } else if status >= 400 {
    tracing::warn!("{sc}{status}{r} | {mc}{method}{r} {full_path} | {dc}{elapsed}ms{r} | {ip}");
  } else {
    tracing::info!("{sc}{status}{r} | {mc}{method}{r} {full_path} | {dc}{elapsed}ms{r} | {ip}");
  }
  response
}
