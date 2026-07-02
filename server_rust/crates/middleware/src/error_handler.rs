use axum::Json;
use axum::body::Body;
use axum::http::{Method, StatusCode, Uri};
use axum::response::{IntoResponse, Response};
use http_body_util::BodyExt;
use serde_json::json;

// 404 处理（对齐 NestJS：HTTP 404 + {code:404, msg:"Cannot GET /xxx"}）
pub async fn not_found_handler(method: Method, uri: Uri) -> Response {
  (
    StatusCode::NOT_FOUND,
    Json(json!({ "code": 404, "msg": format!("Cannot {} {}", method, uri.path()) })),
  )
    .into_response()
}

// 中间件：把 Axum 默认的 405 (Method Not Allowed) 转为 404 JSON
// 对齐 NestJS 行为：错误方法返回 HTTP 404 + {code:404, msg:"Cannot METHOD /path"}
pub async fn method_not_allowed_to_not_found(
  req: axum::http::Request<Body>,
  next: axum::middleware::Next,
) -> Response {
  let method = req.method().clone();
  let path = req.uri().path().to_string();
  let res = next.run(req).await;
  if res.status() == StatusCode::METHOD_NOT_ALLOWED {
    return (
      StatusCode::NOT_FOUND,
      Json(json!({ "code": 404, "msg": format!("Cannot {} {}", method, path) })),
    )
      .into_response();
  }
  res
}

// 中间件：把 Axum 默认的 422 (JSON 反序列化失败) 转为 400 + VALIDATION_FAILED 信封
// 对齐 NestJS ValidationPipe 的行为：缺字段/类型不匹配 → HTTP 400
pub async fn unprocessable_to_validation(
  req: axum::http::Request<Body>,
  next: axum::middleware::Next,
) -> Response {
  let res = next.run(req).await;
  if res.status() == StatusCode::UNPROCESSABLE_ENTITY {
    // 提取原始错误消息作为 msg
    let (_parts, body) = res.into_parts();
    let bytes = body.collect().await.map(|b| b.to_bytes()).unwrap_or_default();
    let msg = String::from_utf8_lossy(&bytes);
    let msg_str = if msg.is_empty() { "请求体解析失败".to_string() } else { msg.into_owned() };
    return (
      StatusCode::BAD_REQUEST,
      Json(json!({ "code": 400, "msg": msg_str, "errCode": "VALIDATION_FAILED" })),
    )
      .into_response();
  }
  res
}
