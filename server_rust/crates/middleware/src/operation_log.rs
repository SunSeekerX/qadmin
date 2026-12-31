use axum::body::Body;
use axum::extract::{MatchedPath, State};
use axum::http::Request;
use axum::middleware::Next;
use axum::response::Response;
use http_body_util::BodyExt;

use qadmin_core::auth::{CurrentUser, RouteMetadata};
use qadmin_core::perm_registry;
use qadmin_infra::app_state::AppState;

use std::time::Instant;

// UTF-8 安全截断：在 max_bytes 附近找到合法的字符边界
fn truncate_utf8(s: &str, max_bytes: usize) -> &str {
  if s.len() <= max_bytes { return s; }
  let mut end = max_bytes;
  while end > 0 && !s.is_char_boundary(end) {
    end -= 1;
  }
  &s[..end]
}

// 日志脱敏：按字段名 denylist 打码 JSON 请求体，防密码/第三方密钥写入操作日志（denylist 与 NestJS/Go 一致）
fn is_sensitive_key(key: &str) -> bool {
  let lower = key.to_lowercase();
  [
    "pass", "pwd", "secret", "token", "apikey", "accesskey", "secretkey", "privatekey", "salt",
    "credential", "authorization",
  ]
  .iter()
  .any(|kw| lower.contains(kw))
}

fn scrub_value(value: &mut serde_json::Value) {
  match value {
    serde_json::Value::Object(map) => {
      for (key, val) in map.iter_mut() {
        if is_sensitive_key(key) {
          *val = serde_json::Value::String("***".to_string());
        } else {
          scrub_value(val);
        }
      }
    }
    serde_json::Value::Array(arr) => {
      for item in arr.iter_mut() {
        scrub_value(item);
      }
    }
    _ => {}
  }
}

// 解析 JSON 请求体并打码命中 denylist 的字段；非 JSON 原样返回
fn scrub_sensitive_json(raw: &str) -> String {
  match serde_json::from_str::<serde_json::Value>(raw) {
    Ok(mut value) => {
      scrub_value(&mut value);
      serde_json::to_string(&value).unwrap_or_else(|_| raw.to_string())
    }
    Err(_) => raw.to_string(),
  }
}

// 从请求头提取客户端 IP，回退到 socket remote address
fn extract_client_ip(req: &Request<Body>) -> String {
  if let Some(xff) = req.headers().get("x-forwarded-for").and_then(|v| v.to_str().ok()) {
    if let Some(first) = xff.split(',').next() {
      let trimmed = first.trim();
      if !trimmed.is_empty() {
        return trimmed.to_string();
      }
    }
  }
  if let Some(real_ip) = req.headers().get("x-real-ip").and_then(|v| v.to_str().ok()) {
    let trimmed = real_ip.trim();
    if !trimmed.is_empty() {
      return trimmed.to_string();
    }
  }
  // 回退到 socket remote address
  if let Some(connect_info) = req.extensions().get::<axum::extract::ConnectInfo<std::net::SocketAddr>>() {
    return connect_info.0.ip().to_string();
  }
  String::new()
}

// 对标 NestJS OperationLogInterceptor: 请求完成后异步写入 monitor_oper_log 表
pub async fn operation_log_middleware(
  State(state): State<AppState>,
  req: Request<Body>,
  next: Next,
) -> Response {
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

  // 只有显式配置了 log_option 的路由才记录操作日志
  let Some(log_opt) = &meta.log_option else {
    return next.run(req).await;
  };

  let method = req.method().to_string();
  let path = req.uri().path().to_string();
  let title = log_opt.title.clone();
  let business_type = log_opt.business_type.clone() as i32;
  let save_request = log_opt.is_save_request_data;
  let save_response = log_opt.is_save_response_data;
  let user_id = req.extensions().get::<CurrentUser>().map(|u| u.user_id);
  let oper_ip = extract_client_ip(&req);

  // 捕获请求体（限 64KB）
  let (param_value, actual_req) = if save_request {
    let (parts, body) = req.into_parts();
    let bytes = body.collect().await.map(|b| b.to_bytes()).unwrap_or_default();
    let param_str = if bytes.len() > 65536 {
      String::from_utf8_lossy(&bytes[..65536]).into_owned()
    } else {
      String::from_utf8_lossy(&bytes).into_owned()
    };
    let scrubbed = scrub_sensitive_json(&param_str);
    let truncated = truncate_utf8(&scrubbed, 2000).to_string();
    (Some(truncated), Request::from_parts(parts, Body::from(bytes)))
  } else {
    (None, req)
  };

  let start = Instant::now();
  let response = next.run(actual_req).await;
  let _elapsed = start.elapsed().as_millis();
  let status_code = response.status().as_u16();
  let status_val = if status_code < 400 { 0i32 } else { 1i32 };

  // 捕获响应体
  let (json_result, error_msg, final_response) = if save_response || status_code >= 400 {
    let (parts, body) = response.into_parts();
    let bytes = body.collect().await.map(|b| b.to_bytes()).unwrap_or_default();
    let body_str = String::from_utf8_lossy(&bytes);

    let result_str = if save_response {
      Some(truncate_utf8(&body_str, 2000).to_string())
    } else {
      None
    };

    let err_msg = if status_code >= 400 {
      // 尝试从 JSON 响应提取 msg 字段
      serde_json::from_str::<serde_json::Value>(&body_str)
        .ok()
        .and_then(|v| v.get("msg").and_then(|m| m.as_str()).map(|s| s.to_string()))
    } else {
      None
    };

    let rebuilt_resp = Response::from_parts(parts, Body::from(bytes));
    (result_str, err_msg, rebuilt_resp)
  } else {
    (None, None, response)
  };

  // 异步写入 monitor_oper_log (fire-and-forget)
  let db = state.db.clone();
  let redis = state.redis.clone();
  let user_id_val = user_id.unwrap_or(0);
  let method_field = format!("{} {}", method, path);
  tokio::spawn(async move {
    use fred::prelude::*;
    let name_key = qadmin_core::redis_keys::admin_name(user_id_val);
    let dept_key = qadmin_core::redis_keys::admin_dept_name(user_id_val);
    let oper_name: String = redis.get(&name_key).await.unwrap_or_else(|_| format!("{user_id_val}"));
    let dept_name: String = redis.get(&dept_key).await.unwrap_or_default();

    let oper_param_val = param_value.unwrap_or_default();
    let json_result_val = json_result.unwrap_or_default();
    let error_msg_val = error_msg.unwrap_or_default();

    // 截断超长字段（UTF-8 安全）
    let oper_param_val = truncate_utf8(&oper_param_val, 2000).to_string();
    let json_result_val = truncate_utf8(&json_result_val, 2000).to_string();
    let error_msg_val = truncate_utf8(&error_msg_val, 2000).to_string();

    let sql = "INSERT INTO mon_oper_log (title, business_type, request_method, method, operator_type, \
       oper_name, dept_name, oper_url, oper_ip, oper_param, json_result, status, errorMsg, oper_time) \
       VALUES (?, ?, ?, ?, '1', ?, ?, ?, ?, ?, ?, ?, ?, NOW())";
    let _ = sea_orm::ConnectionTrait::execute_raw(
      &db,
      sea_orm::Statement::from_sql_and_values(
        sea_orm::DatabaseBackend::MySql,
        sql,
        [
          title.into(),
          business_type.to_string().into(),
          method.into(),
          method_field.into(),
          oper_name.into(),
          dept_name.into(),
          path.into(),
          oper_ip.into(),
          oper_param_val.into(),
          json_result_val.into(),
          status_val.into(),
          error_msg_val.into(),
        ],
      ),
    )
    .await;
  });

  final_response
}
