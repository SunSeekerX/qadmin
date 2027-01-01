use axum::{
  Json,
  body::{Body, Bytes, HttpBody},
  extract::{MatchedPath, Request},
  http::StatusCode,
  middleware::Next,
  response::{IntoResponse, Response},
};
use futures_util::FutureExt;
use qadmin_core::auth::RequestIdentity;
use serde_json::{Value, json};
use std::{
  pin::Pin,
  sync::{
    Arc, Mutex,
    atomic::{AtomicI64, Ordering},
  },
  task::{Context, Poll},
  time::Instant,
};
use uuid::Uuid;

use super::{
  RUNTIME, cap, classify, fingerprint, matched_route, number, path_only, text,
  storage::enqueue,
};

struct CaptureBody {
  inner: Body,
  bytes: Arc<Mutex<Vec<u8>>>,
  max: usize,
  guard: Option<RecordGuard>,
}
impl HttpBody for CaptureBody {
  type Data = Bytes;
  type Error = axum::Error;
  fn poll_frame(
    self: Pin<&mut Self>,
    cx: &mut Context<'_>,
  ) -> Poll<Option<Result<http_body::Frame<Bytes>, Self::Error>>> {
    let this = self.get_mut();
    match Pin::new(&mut this.inner).poll_frame(cx) {
      Poll::Ready(Some(Ok(frame))) => {
        if let Some(data) = frame.data_ref() {
          let mut bytes = this.bytes.lock().unwrap();
          let remaining = this.max.saturating_sub(bytes.len());
          bytes.extend_from_slice(&data[..data.len().min(remaining)])
        };
        if this.inner.is_end_stream() {
          if let Some(guard) = this.guard.take() {
            guard.finish(false)
          }
        };
        Poll::Ready(Some(Ok(frame)))
      }
      Poll::Ready(None) => {
        if let Some(guard) = this.guard.take() {
          guard.finish(false)
        };
        Poll::Ready(None)
      }
      Poll::Ready(Some(Err(error))) => {
        if let Some(guard) = this.guard.take() {
          guard.finish(true)
        };
        Poll::Ready(Some(Err(error)))
      }
      Poll::Pending => Poll::Pending,
    }
  }
  fn is_end_stream(&self) -> bool {
    self.inner.is_end_stream()
  }
  fn size_hint(&self) -> http_body::SizeHint {
    self.inner.size_hint()
  }
}
impl Drop for CaptureBody {
  fn drop(&mut self) {
    if let Some(guard) = self.guard.take() {
      guard.finish(true)
    }
  }
}
struct RecordGuard {
  start: Instant,
  base: Value,
  request: Arc<Mutex<Vec<u8>>>,
  response: Arc<Mutex<Vec<u8>>>,
  identity: RequestIdentity,
  stream: bool,
  diagnostic: Option<qadmin_core::error::ErrorDiagnostic>,
}
pub(super) fn wildcard(pattern: &str, path: &str) -> bool {
  let parts = pattern.split('*').collect::<Vec<_>>();
  if parts.len() == 1 {
    return pattern == path;
  };
  let first = parts[0];
  let last = parts[parts.len() - 1];
  if !path.starts_with(first) || !path.ends_with(last) {
    return false;
  };
  let mut position = first.len();
  let end = path.len().saturating_sub(last.len());
  for part in &parts[1..parts.len() - 1] {
    if position > path.len() {
      return false;
    };
    let Some(index) = path[position..].find(part) else {
      return false;
    };
    if position + index + part.len() > end {
      return false;
    };
    position += index + part.len()
  }
  position <= end
}
impl RecordGuard {
  fn finish(self, aborted: bool) {
    let Some(r) = RUNTIME.get() else { return };
    let cfg = r.config.lock().unwrap().clone();
    let mut row = self.base;
    let duration = (self.start.elapsed().as_millis() as u64).min(u32::MAX as u64);
    row["event_time"] =
      json!(chrono::Utc::now().to_rfc3339_opts(chrono::SecondsFormat::Millis, true));
    row["duration_ms"] = json!(duration);
    row["user_id"] = json!(self.identity.0.load(Ordering::Relaxed));
    row["aborted"] = json!(u8::from(aborted));
    row["threshold_ms"] = json!(cfg.threshold_ms);
    let exemption = if cfg.ignore_streams && self.stream {
      "stream".to_owned()
    } else {
      cfg
        .exemptions
        .iter()
        .find(|e| {
          (e.method == "*" || e.method == text(&row, "method"))
            && (wildcard(&e.path, &text(&row, "path")) || wildcard(&e.path, &text(&row, "route")))
        })
        .map(|e| format!("{} {}", e.method, e.path))
        .unwrap_or_default()
    };
    row["is_slow"] = json!(u8::from(
      exemption.is_empty() && duration >= cfg.threshold_ms as u64
    ));
    row["exemption"] = json!(exemption);
    let body = self.request.lock().unwrap();
    let parsed = serde_json::from_slice::<Value>(&body).ok();
    let params = json!({"body":parsed,"query":row["query"],"params":{}});
    row["request_params"] = json!(cap(&scrub(params).to_string(), 60000));
    if cfg.enabled {
      enqueue("mon_api_access_log", row.clone())
    };
    let response = self.response.lock().unwrap();
    let envelope = serde_json::from_slice::<Value>(&response).unwrap_or(Value::Null);
    let status = number(&row, "status_code");
    let code = number(&envelope, "code");
    if status < 400 && code < 400 && self.diagnostic.is_none() {
      return;
    };
    let mut error = error_row(
      "backend",
      "rust",
      if status >= 400 {
        "api_error"
      } else {
        "business_error"
      },
      &text(&envelope, "msg"),
    );
    for key in [
      "method",
      "path",
      "route",
      "status_code",
      "duration_ms",
      "trace_id",
      "client_request_id",
      "client_ip",
      "user_agent",
    ] {
      error[key] = row[key].clone()
    }
    error["business_code"] = json!(code);
    if let Some(d) = self.diagnostic {
      error["message"] = json!(cap(&d.message, 4000));
      error["stack"] = json!(cap(&d.stack, 12000))
    };
    enqueue("mon_error_log", error)
  }
}
fn scrub(mut value: Value) -> Value {
  qadmin_core::text_utils::scrub_sensitive_value(&mut value);
  value
}
pub(super) fn error_row(source: &str, runtime: &str, kind: &str, message: &str) -> Value {
  let now = chrono::Utc::now().to_rfc3339_opts(chrono::SecondsFormat::Millis, true);
  json!({"event_time":now,"occurred_at":now,"event_id":Uuid::new_v4().to_string(),"source":source,"app":"","runtime":runtime,"error_type":kind,"category":"","fingerprint":"","business_code":0,"message":cap(message,4000),"stack":"","method":"","path":"","route":"","status_code":0,"duration_ms":0,"trace_id":"","client_request_id":"","release":"","session_id":"","user_agent":"","client_ip":"","metadata":""})
}
pub async fn capture(mut req: Request, next: Next) -> Response {
  let start = Instant::now();
  let uri = req.uri().clone();
  let original_path = uri.path().to_owned();
  let incoming = req
    .headers()
    .get("X-Request-Id")
    .and_then(|v| v.to_str().ok())
    .unwrap_or("");
  let valid = incoming.len() <= 64
    && !incoming.is_empty()
    && incoming
      .bytes()
      .all(|c| c.is_ascii_alphanumeric() || c == b'_' || c == b'-');
  let trace = if valid {
    incoming.to_owned()
  } else {
    format!("r{}", &Uuid::new_v4().simple().to_string()[..10])
  };
  req
    .headers_mut()
    .insert("X-Request-Id", trace.parse().unwrap());
  let identity = RequestIdentity(Arc::new(AtomicI64::new(0)));
  req.extensions_mut().insert(identity.clone());
  let method = req.method().to_string();
  let route = req
    .extensions()
    .get::<MatchedPath>()
    .map(|v| v.as_str().to_string())
    .unwrap_or_else(|| original_path.clone());
  let client_id = req
    .headers()
    .get("X-Client-Request-Id")
    .and_then(|v| v.to_str().ok())
    .unwrap_or("")
    .to_owned();
  let ua = req
    .headers()
    .get("user-agent")
    .and_then(|v| v.to_str().ok())
    .unwrap_or("")
    .to_owned();
  let ip = req
    .headers()
    .get("x-forwarded-for")
    .or_else(|| req.headers().get("x-real-ip"))
    .and_then(|v| v.to_str().ok())
    .unwrap_or("")
    .split(',')
    .next()
    .unwrap_or("")
    .trim()
    .to_owned();
  let request = Arc::new(Mutex::new(Vec::new()));
  let is_json = req
    .headers()
    .get("content-type")
    .and_then(|v| v.to_str().ok())
    .unwrap_or("")
    .contains("json");
  let (parts, body) = req.into_parts();
  let req = Request::from_parts(
    parts,
    Body::new(CaptureBody {
      inner: body,
      bytes: request.clone(),
      max: if is_json { 1024 * 1024 } else { 0 },
      guard: None,
    }),
  );
  let response = match std::panic::AssertUnwindSafe(next.run(req))
    .catch_unwind()
    .await
  {
    Ok(response) => response,
    Err(payload) => {
      let message = payload
        .downcast_ref::<String>()
        .cloned()
        .or_else(|| payload.downcast_ref::<&str>().map(|s| s.to_string()))
        .unwrap_or_else(|| "panic".into());
      tracing::error!("请求panic: {message}");
      let mut response = (
        StatusCode::INTERNAL_SERVER_ERROR,
        Json(json!({"code":500,"msg":"服务器内部错误"})),
      )
        .into_response();
      response
        .extensions_mut()
        .insert(qadmin_core::error::ErrorDiagnostic {
          message,
          stack: std::backtrace::Backtrace::force_capture().to_string(),
        });
      response
    }
  };
  let (mut parts, body) = response.into_parts();
  parts.headers.insert("X-Request-Id", trace.parse().unwrap());
  let path = strip_prefix(&original_path);
  if !original_path.starts_with("/api") {
    return Response::from_parts(parts, body);
  };
  let response = Arc::new(Mutex::new(Vec::new()));
  let query = uri.query().unwrap_or("");
  let query = scrub(json!(
    reqwest::Url::parse(&format!("http://observability.invalid/?{query}"))
      .unwrap()
      .query_pairs()
      .map(|(k, v)| (k.into_owned(), Value::String(v.into_owned())))
      .collect::<serde_json::Map<_, _>>()
  ));
  let base = json!({"event_id":Uuid::new_v4().to_string(),"runtime":"rust","worker_id":format!("{}_rust",std::process::id()),"method":method,"path":cap(&path,512),"route":matched_route(&route),"query":cap(&query.to_string(),2048),"status_code":parts.status.as_u16(),"trace_id":trace,"client_request_id":cap(&client_id,128),"client_ip":cap(&ip,128),"user_agent":cap(&ua,512)});
  let stream = parts
    .headers
    .get("content-type")
    .and_then(|v| v.to_str().ok())
    .unwrap_or("")
    .starts_with("text/event-stream")
    || parts.status.as_u16() == 101;
  let diagnostic = parts
    .extensions
    .get::<qadmin_core::error::ErrorDiagnostic>()
    .cloned();
  let guard = RecordGuard {
    start,
    base,
    request,
    response: response.clone(),
    identity,
    stream,
    diagnostic,
  };
  if body.is_end_stream() {
    guard.finish(false);
    Response::from_parts(parts, body)
  } else {
    Response::from_parts(
      parts,
      Body::new(CaptureBody {
        inner: body,
        bytes: response,
        max: 4096,
        guard: Some(guard),
      }),
    )
  }
}
pub(super) fn strip_prefix(path: &str) -> String {
  for prefix in ["/api-go", "/api-nest", "/api-rust", "/api"] {
    if path == prefix {
      return "/".into();
    };
    if let Some(rest) = path.strip_prefix(&format!("{prefix}/")) {
      return format!("/{rest}");
    }
  }
  path.to_owned()
}

