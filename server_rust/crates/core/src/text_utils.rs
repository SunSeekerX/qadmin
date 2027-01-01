use std::net::SocketAddr;
use std::sync::LazyLock;

use axum::http::HeaderMap;
use regex::Regex;
use serde_json::Value;

static PLACEHOLDER_RE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\{(\w+)\}").unwrap());

// UTF-8 安全截断：在 max_bytes 附近找到合法的字符边界
pub fn truncate_utf8(s: &str, max_bytes: usize) -> &str {
  if s.len() <= max_bytes {
    return s;
  }
  let mut end = max_bytes;
  while end > 0 && !s.is_char_boundary(end) {
    end -= 1;
  }
  &s[..end]
}

// 模板占位符替换：{key} -> params[key]，缺失键保留原占位符
pub fn render_template(content: &str, params: Option<&Value>) -> String {
  let Some(obj) = params.and_then(|v| v.as_object()) else {
    return content.to_string();
  };
  PLACEHOLDER_RE
    .replace_all(content, |caps: &regex::Captures| {
      let key = &caps[1];
      match obj.get(key) {
        Some(Value::String(s)) => s.clone(),
        Some(v) => v.to_string(),
        None => format!("{{{key}}}"),
      }
    })
    .into_owned()
}

// 日志脱敏：按字段名 denylist 判定敏感键（与 NestJS/Go 一致）
pub fn is_sensitive_key(key: &str) -> bool {
  let lower = key.to_lowercase();
  [
    "pass",
    "pwd",
    "secret",
    "token",
    "apikey",
    "accesskey",
    "secretkey",
    "privatekey",
    "salt",
    "credential",
    "authorization",
  ]
  .iter()
  .any(|kw| lower.contains(kw))
}

pub fn scrub_sensitive_value(value: &mut Value) {
  match value {
    Value::Object(map) => {
      for (key, val) in map.iter_mut() {
        if is_sensitive_key(key) {
          *val = Value::String("***".to_string());
        } else {
          scrub_sensitive_value(val);
        }
      }
    }
    Value::Array(arr) => {
      for item in arr.iter_mut() {
        scrub_sensitive_value(item);
      }
    }
    _ => {}
  }
}

// 解析 JSON 请求体并打码命中 denylist 的字段；非 JSON 原样返回
pub fn scrub_sensitive_json(raw: &str) -> String {
  match serde_json::from_str::<Value>(raw) {
    Ok(mut value) => {
      scrub_sensitive_value(&mut value);
      serde_json::to_string(&value).unwrap_or_else(|_| raw.to_string())
    }
    Err(_) => raw.to_string(),
  }
}

// 从请求头提取客户端 IP (X-Forwarded-For 第一段 > X-Real-IP > SocketAddr)
pub fn extract_client_ip(headers: &HeaderMap, remote_addr: Option<SocketAddr>) -> String {
  if let Some(xff) = headers.get("x-forwarded-for").and_then(|v| v.to_str().ok()) {
    if let Some(first) = xff.split(',').next() {
      let trimmed = first.trim();
      if !trimmed.is_empty() {
        return trimmed.to_string();
      }
    }
  }
  if let Some(real_ip) = headers.get("x-real-ip").and_then(|v| v.to_str().ok()) {
    let trimmed = real_ip.trim();
    if !trimmed.is_empty() {
      return trimmed.to_string();
    }
  }
  remote_addr.map(|a| a.ip().to_string()).unwrap_or_default()
}
