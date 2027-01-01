pub mod auth_cache;
pub mod content_decode;
pub mod data_scope;
pub mod demo_guard;
pub mod error_handler;
pub mod jwt_auth;
pub mod operation_log;
pub mod permission_guard;
pub mod repeat_submit;
pub mod request_log;
pub mod request_monitor;
pub mod role_guard;
pub mod throttle;

use axum::body::Body;
use axum::extract::MatchedPath;
use axum::http::Request;
use axum::middleware::Next;
use axum::response::Response;

use qadmin_core::auth::RouteMetadata;
use qadmin_core::i18n;
use qadmin_core::perm_registry;

// i18n 语言协商中间件，置于业务路由前：按 env 开关 + Accept-Language 算出语言，
// 用 task_local scope 包裹下游，使 AppError::into_response 能同步读到请求语言（对齐 NestJS I18nMiddleware）
pub async fn i18n_middleware(req: Request<Body>, next: Next) -> Response {
  let accept = req
    .headers()
    .get(axum::http::header::ACCEPT_LANGUAGE)
    .and_then(|v| v.to_str().ok())
    .unwrap_or("");
  let lang = i18n::resolve_lang(accept);
  i18n::run_with_lang(lang, next.run(req)).await
}

// 按段边界剥离 API 全局前缀（支持 /api、/api-rust 等任意前缀，避免 /api 误截 /api-rust）
pub(crate) fn strip_api_prefix<'a>(path: &'a str, api_prefix: &str) -> &'a str {
  let prefix = api_prefix.trim_end_matches('/');
  if prefix.is_empty() {
    return path;
  }
  if path == prefix {
    return "/";
  }
  if let Some(rest) = path.strip_prefix(prefix) {
    if rest.starts_with('/') {
      return rest;
    }
  }
  path
}

// 统一解析路由元数据：优先读 per-route Extension，读不到则从全局 perm_registry 按 MatchedPath 查找
pub(crate) fn resolve_route_meta(req: &Request<Body>, api_prefix: &str) -> RouteMetadata {
  if let Some(meta) = req.extensions().get::<RouteMetadata>() {
    return meta.clone();
  }
  let method = req.method().as_str();
  let matched = req
    .extensions()
    .get::<MatchedPath>()
    .map(|p| p.as_str())
    .unwrap_or("");
  let path = strip_api_prefix(matched, api_prefix);
  perm_registry::lookup(&perm_registry::make_key(method, path)).unwrap_or_default()
}
