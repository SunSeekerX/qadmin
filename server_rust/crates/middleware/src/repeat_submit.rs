use axum::body::Body;
use axum::extract::{MatchedPath, State};
use axum::http::Request;
use axum::middleware::Next;
use axum::response::Response;

use qadmin_core::auth::{CurrentUser, RouteMetadata};
use qadmin_core::error::{AppError, IntoCacheError};
use qadmin_core::perm_registry;
use qadmin_core::redis_keys;
use qadmin_infra::app_state::AppState;

use fred::prelude::*;

// 对 query string 排序，消除参数顺序差异
fn normalize_query(query: Option<&str>) -> String {
  let Some(q) = query else { return String::new() };
  if q.is_empty() { return String::new() }
  let mut pairs: Vec<&str> = q.split('&').collect();
  pairs.sort_unstable();
  pairs.join("&")
}

// FNV-1a 64bit hash
fn fnv1a_hash(data: &[u8]) -> u64 {
  let mut hash: u64 = 0xcbf29ce484222325;
  for &byte in data {
    hash ^= byte as u64;
    hash = hash.wrapping_mul(0x100000001b3);
  }
  hash
}

// 判断 Content-Type 是否为 multipart
fn is_multipart(req: &Request<Body>) -> bool {
  req.headers()
    .get("content-type")
    .and_then(|v| v.to_str().ok())
    .map(|ct| ct.starts_with("multipart/"))
    .unwrap_or(false)
}

pub async fn repeat_submit_middleware(
  State(state): State<AppState>,
  req: Request<Body>,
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

  let Some(opt) = &meta.repeat_submit else {
    return Ok(next.run(req).await);
  };

  let method = req.method().as_str().to_string();
  let path = req.uri().path().to_string();
  let query_normalized = normalize_query(req.uri().query());
  let user_id = req
    .extensions()
    .get::<CurrentUser>()
    .map(|u| u.user_id)
    .unwrap_or(0);
  let multipart = is_multipart(&req);

  // multipart 请求不缓冲 body（文件可能很大），只用路径维度判重
  // 这和 NestJS 行为一致：NestJS 的 request.body 在 multipart 时只含表单字段不含文件
  let (body_hash, rebuilt_req) = if multipart {
    (0u64, req)
  } else {
    // JSON / form-urlencoded: 缓冲 body 做 hash（限 1MB，超过直接拒绝）
    let (parts, body) = req.into_parts();
    let bytes = match axum::body::to_bytes(body, 1024 * 1024).await {
      Ok(b) => b,
      Err(_) => return Err(AppError::BadRequest("请求体过大".into())),
    };
    let hash = fnv1a_hash(&bytes);
    (hash, Request::from_parts(parts, Body::from(bytes)))
  };

  // key = qadmin:admin:repeat:{userId}:{method}:{path}[?{query}]:{bodyHash}
  // 对齐 NestJS AdminKeys.repeatSubmit(url)，此处 url 包含用户/方法/路径/查询/body hash 维度
  let url = if query_normalized.is_empty() {
    format!("{user_id}:{method}:{path}:{body_hash:x}")
  } else {
    format!("{user_id}:{method}:{path}?{query_normalized}:{body_hash:x}")
  };
  let key = redis_keys::admin_repeat_submit(&url);
  let interval = opt.interval.max(1) as i64;

  let set_result: bool = state
    .redis
    .set(
      &key,
      "1",
      Some(Expiration::EX(interval)),
      Some(SetOptions::NX),
      false,
    )
    .await
    .cache_err()?;

  if !set_result {
    return Err(AppError::BadRequest("请求过于频繁，请稍后重试".into()));
  }

  Ok(next.run(rebuilt_req).await)
}
