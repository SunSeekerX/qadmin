use axum::body::Body;
use axum::http::Request;
use axum::middleware::Next;
use axum::response::Response;

use qadmin_core::i18n;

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
