//! Global API access and browser/backend error monitoring; shared Go/Nest tables and cursors.
use axum::{
  Extension, Json, Router,
  body::{Body, Bytes, HttpBody},
  extract::{MatchedPath, Query, Request, State},
  http::StatusCode,
  middleware::Next,
  response::{IntoResponse, Response},
  routing::{delete, get, post},
};
use base64::{Engine, engine::general_purpose::URL_SAFE_NO_PAD};
use fred::prelude::*;
use futures_util::FutureExt;
use qadmin_core::{
  auth::{RequestIdentity, RouteMetadata, perm, public},
  error::{AppError, AppResult},
  redis_keys,
};
use qadmin_infra::app_state::AppState;
use regex::Regex;
use sea_orm::{ConnectionTrait, DbBackend, Statement};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use sha2::{Digest, Sha256};
use std::{
  collections::{HashMap, VecDeque},
  pin::Pin,
  sync::{
    Arc, LazyLock, Mutex, OnceLock,
    atomic::{AtomicBool, AtomicI64, AtomicU64, Ordering},
  },
  task::{Context, Poll},
  time::{Duration, Instant},
};
use uuid::Uuid;
#[path = "api_observability_sql.rs"]
mod sql;
#[derive(Clone, Serialize, Deserialize)]
struct Exemption {
  method: String,
  path: String,
}
#[derive(Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
struct Config {
  enabled: bool,
  threshold_ms: u32,
  ignore_streams: bool,
  exemptions: Vec<Exemption>,
}
impl Default for Config {
  fn default() -> Self {
    Self {
      enabled: std::env::var("API_ACCESS_LOG_ENABLE").as_deref() != Ok("false"),
      threshold_ms: 2000,
      ignore_streams: true,
      exemptions: vec![
        Exemption {
          method: "GET".into(),
          path: "/monitor/diagnostics/cpu-profile".into(),
        },
        Exemption {
          method: "GET".into(),
          path: "/monitor/diag/cpu-profile".into(),
        },
      ],
    }
  }
}
struct Runtime {
  state: AppState,
  client: reqwest::Client,
  config: Mutex<Config>,
  queue: Mutex<VecDeque<(String, Value)>>,
  closed: AtomicBool,
  dropped: AtomicU64,
  overflow_logged_at: AtomicI64,
  wake: tokio::sync::Notify,
  refresh: tokio::sync::Mutex<()>,
  flush_lock: tokio::sync::Mutex<()>,
}
static RUNTIME: OnceLock<Arc<Runtime>> = OnceLock::new();
fn runtime() -> AppResult<&'static Arc<Runtime>> {
  RUNTIME
    .get()
    .ok_or_else(|| AppError::ServiceUnavailable("日志未初始化".into()))
}
fn invalid(msg: &str) -> AppError {
  AppError::Validation(msg.into())
}
fn cap(value: &str, limit: usize) -> String {
  let mut end = limit.min(value.len());
  while !value.is_char_boundary(end) {
    end -= 1
  }
  value[..end].to_owned()
}
fn text(v: &Value, key: &str) -> String {
  v[key].as_str().unwrap_or("").to_owned()
}
fn number(v: &Value, key: &str) -> i64 {
  v[key]
    .as_i64()
    .or_else(|| v[key].as_u64().map(|n| n as i64))
    .or_else(|| v[key].as_str().and_then(|v| v.parse().ok()))
    .unwrap_or(0)
}
fn sha(value: &str) -> String {
  hex::encode(Sha256::digest(value.as_bytes()))
}
fn path_only(path: &str) -> String {
  reqwest::Url::parse(path)
    .or_else(|_| reqwest::Url::parse(&format!("http://observability.invalid{path}")))
    .map(|u| cap(u.path(), 512))
    .unwrap_or_else(|_| cap(path.split(['?', '#']).next().unwrap_or(""), 512))
}
fn normalized_path(path: &str) -> String {
  static RE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"^/api(?:-go|-nest|-rust)?/").unwrap());
  let re = &*RE;
  let path = re.replace(path, "/");
  path
    .split('/')
    .map(|p| {
      if !p.is_empty() && p.bytes().all(|b| b.is_ascii_digit()) {
        ":id"
      } else {
        p
      }
    })
    .collect::<Vec<_>>()
    .join("/")
}
fn classify(kind: &str, status: i64, code: i64, msg: &str) -> &'static str {
  let effective = if status >= 400 { status } else { code };
  if kind == "layout_warning" || msg.starts_with("ResizeObserver loop") {
    "layout"
  } else if [408, 502, 503, 504, 521, 522, 523, 524, 525, 526, 529].contains(&effective) {
    "environment"
  } else if (400..500).contains(&effective) || effective == 601 {
    "access"
  } else if effective == 0 && ["api_error", "network_error", "timeout_error"].contains(&kind) {
    "environment"
  } else {
    "application"
  }
}
fn fingerprint(row: &Value) -> String {
  static MESSAGE_SPACES: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"[ \t\r\n]+").unwrap());
  static TRACE_SUFFIX: LazyLock<Regex> =
    LazyLock::new(|| Regex::new(r" ?\(trace: [A-Za-z0-9._:-]{1,128}\)$").unwrap());
  let message = MESSAGE_SPACES
    .replace_all(row["message"].as_str().unwrap_or(""), " ")
    .trim_matches(|c: char| c.is_whitespace() || c == '\u{feff}')
    .to_string();
  let message = TRACE_SUFFIX.replace(&message, "");
  let value = format!(
    "{}\n{}\n{}\n{}\n{}\n{}\n{}\n{}",
    text(row, "source"),
    text(row, "error_type"),
    text(row, "method").to_uppercase(),
    normalized_path(&text(row, "path")),
    number(row, "status_code"),
    number(row, "business_code"),
    message,
    text(row, "stack")
      .split('\n')
      .take(5)
      .collect::<Vec<_>>()
      .join("\n")
  );
  sha(&value)[..32].into()
}
fn enqueue(table: &str, mut row: Value) {
  let Some(r) = RUNTIME.get() else { return };
  if r.closed.load(Ordering::Relaxed) {
    return;
  };
  if table == "mon_error_log" {
    row["category"] = json!(classify(
      &text(&row, "error_type"),
      number(&row, "status_code"),
      number(&row, "business_code"),
      &text(&row, "message")
    ));
    row["fingerprint"] = json!(fingerprint(&row))
  };
  let mut q = r.queue.lock().unwrap();
  if q.len() >= 5000 {
    for _ in 0..100 {
      q.pop_front();
    }
    let dropped = r.dropped.fetch_add(100, Ordering::Relaxed) + 100;
    let now = chrono::Utc::now().timestamp();
    let previous = r.overflow_logged_at.load(Ordering::Relaxed);
    if now - previous >= 60
      && r
        .overflow_logged_at
        .compare_exchange(previous, now, Ordering::Relaxed, Ordering::Relaxed)
        .is_ok()
    {
      tracing::warn!("API日志缓冲已满,累计丢弃={dropped}")
    }
  };
  q.push_back((table.into(), row));
  if q.len() >= 200 {
    r.wake.notify_one()
  }
}
async fn execute(
  r: &Runtime,
  sql: &str,
  params: &[(String, String)],
  body: Option<String>,
) -> AppResult<String> {
  let cfg = r
    .state
    .config
    .clickhouse
    .as_ref()
    .ok_or_else(|| AppError::ServiceUnavailable("ClickHouse未配置".into()))?;
  let mut args = vec![
    ("database".into(), cfg.database.clone()),
    ("date_time_input_format".into(), "best_effort".into()),
  ];
  for (key, value) in params {
    args.push((format!("param_{key}"), value.clone()))
  }
  let req = if let Some(body) = body {
    args.push(("query".into(), sql.into()));
    r.client.post(&cfg.url).query(&args).body(body)
  } else {
    r.client.post(&cfg.url).query(&args).body(sql.to_owned())
  };
  let req = req
    .basic_auth(&cfg.user, Some(&cfg.password))
    .build()
    .map_err(|e| AppError::Internal(e.to_string()))?;
  let response = qadmin_infra::http_client::logged_send(&r.client, req, "APIObservability")
    .await
    .map_err(|e| {
      tracing::error!("API日志ClickHouse请求失败: {e:?}");
      AppError::ServiceUnavailable("日志存储暂时不可用".into())
    })?;
  let status = response.status();
  let text = response
    .text()
    .await
    .map_err(|e| AppError::ServiceUnavailable(e.to_string()))?;
  if !status.is_success() {
    tracing::error!("API日志ClickHouse失败 status={status} error={text}");
    return Err(AppError::ServiceUnavailable("日志存储暂时不可用".into()));
  };
  Ok(text)
}
async fn query(r: &Runtime, sql: &str, params: &[(String, String)]) -> AppResult<Vec<Value>> {
  execute(r, &format!("{sql} FORMAT JSONEachRow"), params, None)
    .await?
    .lines()
    .filter(|s| !s.is_empty())
    .map(|s| serde_json::from_str(s).map_err(|e| AppError::Internal(e.to_string())))
    .collect()
}
async fn flush(r: &Runtime) {
  let _lock = r.flush_lock.lock().await;
  let batch = {
    let mut queue = r.queue.lock().unwrap();
    let n = queue.len().min(200);
    queue.drain(..n).collect::<Vec<_>>()
  };
  for table in ["mon_api_access_log", "mon_error_log"] {
    let rows = batch
      .iter()
      .filter(|(t, _)| t == table)
      .map(|(_, v)| v.to_string())
      .collect::<Vec<_>>();
    if rows.is_empty() {
      continue;
    };
    if let Err(error) = execute(
      r,
      &format!("INSERT INTO {table} FORMAT JSONEachRow"),
      &[],
      Some(rows.join("\n")),
    )
    .await
    {
      tracing::error!("API日志写入失败,本批不重放: {error:?}");
      tokio::time::sleep(Duration::from_secs(5)).await;
      break;
    }
  }
}
fn validate_config(c: &mut Config) -> AppResult<()> {
  if c.threshold_ms == 0 || c.exemptions.len() > 100 {
    return Err(invalid("阈值至少1毫秒,豁免规则最多100条"));
  };
  for e in &mut c.exemptions {
    if ![
      "*", "GET", "POST", "PUT", "PATCH", "DELETE", "HEAD", "OPTIONS",
    ]
    .contains(&e.method.as_str())
      || !e.path.starts_with('/')
      || e.path.len() > 512
      || e.path.chars().any(|c| "?\r\n\t ".contains(c))
    {
      return Err(invalid("豁免规则无效"));
    };
    e.path = e
      .path
      .split('/')
      .map(|p| if p.starts_with(':') { ":id" } else { p })
      .collect::<Vec<_>>()
      .join("/")
  }
  Ok(())
}
async fn reload(r: &Runtime) -> AppResult<Config> {
  let _lock = r.refresh.lock().await;
  let rows = r
    .state
    .db_admin
    .query_one_raw(Statement::from_string(
      DbBackend::MySql,
      "SELECT value FROM mon_api_access_config WHERE id=1".to_owned(),
    ))
    .await
    .map_err(|e| AppError::Database(e.to_string()))?;
  let mut cfg = if let Some(row) = rows {
    serde_json::from_str::<Config>(
      &row
        .try_get::<String>("", "value")
        .map_err(|e| AppError::Database(e.to_string()))?,
    )
    .map_err(|e| invalid(&e.to_string()))?
  } else {
    Config::default()
  };
  validate_config(&mut cfg)?;
  *r.config.lock().unwrap() = cfg.clone();
  Ok(cfg)
}
pub async fn initialize(state: AppState) {
  let client = reqwest::Client::builder()
    .timeout(Duration::from_secs(8))
    .build()
    .expect("observability client");
  let r = Arc::new(Runtime {
    state,
    client,
    config: Mutex::new(Config::default()),
    queue: Mutex::new(VecDeque::new()),
    closed: AtomicBool::new(false),
    dropped: AtomicU64::new(0),
    overflow_logged_at: AtomicI64::new(0),
    wake: tokio::sync::Notify::new(),
    refresh: tokio::sync::Mutex::new(()),
    flush_lock: tokio::sync::Mutex::new(()),
  });
  for (method, path, permission, title, kind) in [
    (
      "GET",
      "/monitor/api-access/logs",
      "monitor:api_access:list",
      "",
      0,
    ),
    (
      "GET",
      "/monitor/api-access/config",
      "monitor:api_access:list",
      "",
      0,
    ),
    (
      "PUT",
      "/monitor/api-access/config",
      "monitor:api_access:edit",
      "API访问监控",
      3,
    ),
    (
      "POST",
      "/monitor/api-access/logs/batch-delete",
      "monitor:api_access:edit",
      "API访问日志",
      4,
    ),
    (
      "DELETE",
      "/monitor/api-access/logs",
      "monitor:api_access:edit",
      "API访问日志",
      9,
    ),
    ("GET", "/monitor/errors/logs", "monitor:errors:list", "", 0),
    (
      "POST",
      "/monitor/errors/logs/batch-delete",
      "monitor:errors:edit",
      "错误日志",
      4,
    ),
    (
      "DELETE",
      "/monitor/errors/logs",
      "monitor:errors:edit",
      "错误日志",
      9,
    ),
  ] {
    let log_option = match kind {
      3 => Some(qadmin_core::auth::log_op(
        title,
        qadmin_core::auth::BusinessType::Update,
      )),
      4 => Some(qadmin_core::auth::log_op(
        title,
        qadmin_core::auth::BusinessType::Delete,
      )),
      9 => Some(qadmin_core::auth::log_op(
        title,
        qadmin_core::auth::BusinessType::Clean,
      )),
      _ => None,
    };
    let prefixed = format!("-rust{path}");
    qadmin_core::perm_registry::register_group(
      &[(method, path), (method, prefixed.as_str())],
      RouteMetadata {
        required_perms: Some(perm(permission)),
        log_option,
        ..Default::default()
      },
    );
  }
  if RUNTIME.set(r.clone()).is_err() {
    return;
  };
  if let Err(e) = reload(&r).await {
    tracing::error!("访问配置初始化失败: {e:?}")
  };
  let writer = r.clone();
  tokio::spawn(async move {
    let mut interval = tokio::time::interval(Duration::from_millis(500));
    loop {
      tokio::select! {_=interval.tick()=>{},_=writer.wake.notified()=>{}};
      if writer.closed.load(Ordering::Relaxed) {
        break;
      };
      flush(&writer).await;
    }
  });
  let refresh = r.clone();
  tokio::spawn(async move {
    let mut interval = tokio::time::interval(Duration::from_secs(10));
    loop {
      interval.tick().await;
      if refresh.closed.load(Ordering::Relaxed) {
        break;
      };
      if let Err(e) = reload(&refresh).await {
        tracing::error!("访问配置刷新失败: {e:?}")
      }
    }
  });
  let sub = r.clone();
  tokio::spawn(async move {
    let subscriber =
      fred::clients::SubscriberClient::new(sub.state.redis.client_config(), None, None, None);
    if let Err(e) = subscriber.init().await {
      tracing::error!("访问配置订阅失败: {e:?}");
      return;
    };
    let mut messages = subscriber.message_rx();
    if let Err(e) = subscriber
      .subscribe(redis_keys::API_ACCESS_CONFIG_CHANNEL)
      .await
    {
      tracing::error!("访问配置订阅失败: {e:?}");
      return;
    };
    while messages.recv().await.is_ok() {
      if let Err(e) = reload(&sub).await {
        tracing::error!("配置广播刷新失败: {e:?}")
      }
    }
  });
}
pub async fn shutdown() {
  if let Some(r) = RUNTIME.get() {
    r.closed.store(true, Ordering::Relaxed);
    r.wake.notify_one();
    let drain = async {
      while !r.queue.lock().unwrap().is_empty() {
        flush(r).await
      }
    };
    if tokio::time::timeout(Duration::from_secs(5), drain)
      .await
      .is_err()
    {
      tracing::warn!(
        "API日志关闭预算耗尽,未保存={}",
        r.queue.lock().unwrap().len()
      )
    }
  }
}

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
fn wildcard(pattern: &str, path: &str) -> bool {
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
  match &mut value {
    Value::Object(map) => {
      let sensitive=Regex::new("(?i)pass|pwd|secret|token|apikey|accesskey|secretkey|privatekey|salt|credential|authorization").unwrap();
      for (k, v) in map {
        *v = if sensitive.is_match(k) {
          json!("***")
        } else {
          scrub(v.take())
        }
      }
    }
    Value::Array(items) => {
      for v in items {
        *v = scrub(v.take())
      }
    }
    _ => {}
  };
  value
}
fn error_row(source: &str, runtime: &str, kind: &str, message: &str) -> Value {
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
fn strip_prefix(path: &str) -> String {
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

fn ok(data: Value) -> Response {
  (
    StatusCode::OK,
    Json(json!({"code":200,"msg":"Ok","data":data})),
  )
    .into_response()
}
async fn get_config() -> AppResult<Response> {
  let config = reload(runtime()?).await?;
  Ok(ok(serde_json::to_value(config).unwrap()))
}
async fn save_config(Json(mut cfg): Json<Config>) -> AppResult<Response> {
  validate_config(&mut cfg)?;
  let r = runtime()?;
  let _lock = r.refresh.lock().await;
  let value = serde_json::to_string(&cfg).map_err(|e| invalid(&e.to_string()))?;
  r.state.db_admin.execute_raw(Statement::from_sql_and_values(DbBackend::MySql,"INSERT INTO mon_api_access_config(id,value,create_time,update_time) VALUES(1,?,UTC_TIMESTAMP(),UTC_TIMESTAMP()) ON DUPLICATE KEY UPDATE value=VALUES(value),update_time=VALUES(update_time)",[value.into()])).await.map_err(|e|AppError::Database(e.to_string()))?;
  *r.config.lock().unwrap() = cfg.clone();
  r.state
    .redis
    .next()
    .publish::<i64, _, _>(
      redis_keys::API_ACCESS_CONFIG_CHANNEL,
      r#"{"entity":"api_access_config","action":"reload"}"#,
    )
    .await
    .map_err(|e| AppError::Cache(e.to_string()))?;
  Ok(ok(serde_json::to_value(cfg).unwrap()))
}
fn integer(
  q: &HashMap<String, String>,
  key: &str,
  default: i64,
  min: i64,
  max: i64,
) -> AppResult<i64> {
  let value = if let Some(v) = q.get(key).filter(|v| !v.is_empty()) {
    v.parse::<i64>()
      .map_err(|_| invalid(&format!("{key}须为整数")))?
  } else {
    default
  };
  if !(min..=max).contains(&value) {
    return Err(invalid(&format!("{key}超出范围")));
  };
  Ok(value)
}
fn choice(q: &HashMap<String, String>, key: &str, choices: &[&str]) -> AppResult<String> {
  let value = q.get(key).cloned().unwrap_or_default();
  if !choices.contains(&value.as_str()) {
    return Err(invalid(&format!("{key}无效")));
  };
  Ok(value)
}
#[derive(Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
struct Cursor {
  timestamp: i64,
  event_id: String,
  duration: u32,
  sort: String,
}
async fn list(q: HashMap<String, String>, errors: bool) -> AppResult<Response> {
  let r = runtime()?;
  let hours = integer(&q, "hours", 24, 1, 2160)?;
  let limit = integer(&q, if errors { "limit" } else { "pageSize" }, 100, 1, 1000)?;
  let sort = q.get("sort").map(String::as_str).unwrap_or("time");
  if !["time", "duration"].contains(&sort) {
    return Err(invalid("sort无效"));
  };
  let now = chrono::Utc::now();
  let end = if let Some(raw) = q.get("endTime").filter(|v| !v.is_empty()) {
    chrono::DateTime::parse_from_rfc3339(raw)
      .map_err(|_| invalid("查询截止时间无效"))?
      .with_timezone(&chrono::Utc)
  } else {
    now
  };
  if end > now + chrono::Duration::minutes(1) || end < now - chrono::Duration::hours(2160) {
    return Err(invalid("查询截止时间无效"));
  };
  let iso =
    |v: chrono::DateTime<chrono::Utc>| v.to_rfc3339_opts(chrono::SecondsFormat::Millis, true);
  let mut params = vec![
    (
      "startTime".into(),
      iso(end - chrono::Duration::hours(hours)),
    ),
    ("endTime".into(), iso(end)),
    ("limit".into(), (limit + 1).to_string()),
  ];
  let mut conditions = vec![
    "event_time >= parseDateTime64BestEffort({startTime:String})".to_owned(),
    "event_time < parseDateTime64BestEffort({endTime:String})".to_owned(),
  ];
  let runtime = choice(
    &q,
    "runtime",
    if errors {
      &["", "browser", "nest", "go", "rust"]
    } else {
      &["", "nestjs", "go", "rust"]
    },
  )?;
  if !runtime.is_empty() {
    conditions.push("runtime={runtime:String}".into());
    params.push(("runtime".into(), runtime))
  };
  let path = q.get("path").cloned().unwrap_or_default();
  if path.len() > if errors { 256 } else { 512 } {
    return Err(invalid("path过长"));
  };
  if !path.is_empty() {
    conditions.push(if errors{"positionCaseInsensitiveUTF8(path,{path:String})>0".into()}else{"(positionCaseInsensitiveUTF8(path,{path:String})>0 OR positionCaseInsensitiveUTF8(route,{path:String})>0)".into()});
    params.push(("path".into(), path))
  };
  if q.get("statusCode").is_some_and(|v| !v.is_empty()) {
    let status = integer(&q, "statusCode", 0, 0, if errors { 65535 } else { 599 })?;
    conditions.push("status_code={statusCode:UInt16}".into());
    params.push(("statusCode".into(), status.to_string()))
  };
  if errors {
    for (key, column, choices) in [
      (
        "category",
        sql::CATEGORY_SQL,
        vec!["", "application", "access", "environment", "layout"],
      ),
      ("source", "source", vec!["", "frontend", "backend"]),
      ("app", "app", vec!["", "admin", "client"]),
    ] {
      let value = choice(&q, key, &choices)?;
      if !value.is_empty() {
        conditions.push(format!("{column}={{{key}:String}}"));
        params.push((key.into(), value))
      }
    }
    if let Some(kind) = q.get("errorType").filter(|v| !v.is_empty()) {
      if kind.len() > 64 {
        return Err(invalid("errorType过长"));
      };
      conditions.push("error_type={errorType:String}".into());
      params.push(("errorType".into(), kind.clone()))
    }
  } else {
    let method = choice(
      &q,
      "method",
      &[
        "", "GET", "POST", "PUT", "PATCH", "DELETE", "HEAD", "OPTIONS",
      ],
    )?;
    if !method.is_empty() {
      conditions.push("method={method:String}".into());
      params.push(("method".into(), method))
    };
    let minimum = integer(&q, "minDuration", 0, 0, u32::MAX as i64)?;
    if minimum > 0 {
      conditions.push("duration_ms>={minDuration:UInt32}".into());
      params.push(("minDuration".into(), minimum.to_string()))
    };
    match choice(&q, "state", &["", "slow", "normal", "exempt"])?.as_str() {
      "slow" => conditions.push("is_slow=1".into()),
      "normal" => conditions.push("is_slow=0 AND exemption=''".into()),
      "exempt" => conditions.push("exemption!=''".into()),
      _ => {}
    }
  };
  let table = if errors {
    "mon_error_log"
  } else {
    "mon_api_access_log"
  };
  let all_where = conditions.join(" AND ");
  let aggregate = if errors {
    format!(
      "count() AS total,countIf(source='frontend') AS frontend,countIf(source='backend') AS backend,uniqExact({}) AS fingerprints",
      sql::FINGERPRINT_SQL
    )
  } else {
    "count() AS total,countIf(is_slow=1) AS slow,countIf(exemption!='') AS exempt,max(duration_ms) AS maxDuration".into()
  };
  let totals = query(
    r,
    &format!("SELECT {aggregate} FROM {table} WHERE {all_where}"),
    &params,
  )
  .await?;
  let counts = totals.first().cloned().unwrap_or_else(|| json!({}));
  if let Some(raw) = q.get("cursor").filter(|v| !v.is_empty()) {
    if raw.len() > 512 {
      return Err(invalid("分页游标无效"));
    };
    let bytes = URL_SAFE_NO_PAD
      .decode(raw)
      .map_err(|_| invalid("分页游标无效"))?;
    let cursor: Cursor = serde_json::from_slice(&bytes).map_err(|_| invalid("分页游标无效"))?;
    if cursor.timestamp <= 0
      || cursor.timestamp > end.timestamp_millis()
      || cursor.sort != sort
      || cursor.event_id.len() > 128
      || (!errors && Uuid::parse_str(&cursor.event_id).is_err())
      || !Regex::new(r"^[A-Za-z0-9:_-]{1,128}$")
        .unwrap()
        .is_match(&cursor.event_id)
    {
      return Err(invalid("分页游标无效"));
    };
    params.push((
      "cursorTime".into(),
      iso(
        chrono::DateTime::from_timestamp_millis(cursor.timestamp)
          .ok_or_else(|| invalid("分页游标无效"))?,
      ),
    ));
    params.push(("cursorId".into(), cursor.event_id));
    params.push(("cursorDuration".into(), cursor.duration.to_string()));
    conditions.push(if sort=="duration"{"(duration_ms,event_time,event_id)<({cursorDuration:UInt32},parseDateTime64BestEffort({cursorTime:String}),{cursorId:String})"}else{"(event_time,event_id)<(parseDateTime64BestEffort({cursorTime:String}),{cursorId:String})"}.into())
  };
  let select = if errors {
    format!(
      "* EXCEPT(category,fingerprint),{} AS event_category,{} AS error_fingerprint",
      sql::CATEGORY_SQL,
      sql::FINGERPRINT_SQL
    )
  } else {
    "*".into()
  };
  let order = if sort == "duration" {
    "duration_ms DESC,event_time DESC,event_id DESC"
  } else {
    "event_time DESC,event_id DESC"
  };
  let mut rows=query(r,&format!("SELECT {select},toUnixTimestamp64Milli(event_time) AS timestamp FROM {table} WHERE {} ORDER BY {order} LIMIT {{limit:UInt32}}",conditions.join(" AND ")),&params).await?;
  let has_next = rows.len() > limit as usize;
  rows.truncate(limit as usize);
  for row in &mut rows {
    let timestamp = number(row, "timestamp");
    row["timestamp"] = json!(timestamp);
    if errors {
      let fields = row.as_object_mut().unwrap();
      let category = fields.remove("event_category").unwrap_or(Value::Null);
      let fingerprint = fields.remove("error_fingerprint").unwrap_or(Value::Null);
      fields.insert("category".into(), category);
      fields.insert("fingerprint".into(), fingerprint);
    }
    if !errors {
      row.as_object_mut().unwrap().remove("event_time");
    }
  }
  let cursor = if has_next {
    let last = rows.last().unwrap();
    URL_SAFE_NO_PAD.encode(
      serde_json::to_vec(&Cursor {
        timestamp: number(last, "timestamp"),
        event_id: text(last, "event_id"),
        duration: number(last, "duration_ms") as u32,
        sort: sort.into(),
      })
      .unwrap(),
    )
  } else {
    String::new()
  };
  let mut result =
    json!({"rows":rows,"total":number(&counts,"total"),"endTime":iso(end),"nextCursor":cursor});
  if errors {
    let mut summary=query(r,&format!("SELECT source,runtime,error_type,status_code,count() AS count,max(event_time) AS last_seen FROM {table} WHERE {all_where} GROUP BY source,runtime,error_type,status_code ORDER BY count DESC LIMIT 100"),&params).await?;
    for row in &mut summary {
      row["count"] = json!(number(row, "count"))
    }
    result["summary"] = json!(summary);
    result["counts"] = json!({"frontend":number(&counts,"frontend"),"backend":number(&counts,"backend"),"fingerprints":number(&counts,"fingerprints")});
    result["hours"] = json!(hours);
    result["limit"] = json!(limit)
  } else {
    result["summary"] = json!({"slow":number(&counts,"slow"),"exempt":number(&counts,"exempt"),"maxDuration":number(&counts,"maxDuration")})
  };
  Ok(ok(result))
}
async fn access_list(Query(q): Query<HashMap<String, String>>) -> AppResult<Response> {
  list(q, false).await
}
async fn error_list(Query(q): Query<HashMap<String, String>>) -> AppResult<Response> {
  list(q, true).await
}
async fn mutation(input: Option<Value>, errors: bool) -> AppResult<Response> {
  let table = if errors {
    "mon_error_log"
  } else {
    "mon_api_access_log"
  };
  let mut params = Vec::new();
  let sql = if let Some(input) = input {
    let records = input["records"]
      .as_array()
      .filter(|v| !v.is_empty() && v.len() <= 1000)
      .ok_or_else(|| invalid("records须为1至1000条记录"))?;
    let mut tuples = Vec::new();
    for (i, row) in records.iter().enumerate() {
      let timestamp = number(row, "timestamp");
      let id = text(row, "eventId");
      if !(1..=10413791999999).contains(&timestamp)
        || id.len() > 128
        || (!errors && Uuid::parse_str(&id).is_err())
      {
        return Err(invalid("选中记录无效"));
      };
      params.push((
        format!("time{i}"),
        chrono::DateTime::from_timestamp_millis(timestamp)
          .ok_or_else(|| invalid("记录时间无效"))?
          .to_rfc3339_opts(chrono::SecondsFormat::Millis, true),
      ));
      params.push((
        format!("id{i}"),
        if errors { id } else { id.to_lowercase() },
      ));
      let tuple = if errors {
        let fp = text(row, "fingerprint");
        if !Regex::new("^[0-9a-fA-F]{32}$").unwrap().is_match(&fp) {
          return Err(invalid("错误指纹无效"));
        };
        params.push((format!("fp{i}"), fp));
        format!("(parseDateTime64BestEffort({{time{i}:String}}),{{id{i}:String}},{{fp{i}:String}})")
      } else {
        format!("(parseDateTime64BestEffort({{time{i}:String}}),{{id{i}:String}})")
      };
      tuples.push(tuple)
    }
    format!(
      "DELETE FROM {table} WHERE (event_time,event_id{}) IN ({}) SETTINGS lightweight_deletes_sync=1",
      if errors {
        format!(",{}", sql::FINGERPRINT_SQL)
      } else {
        String::new()
      },
      tuples.join(",")
    )
  } else {
    format!("TRUNCATE TABLE {table} SETTINGS max_table_size_to_drop=0")
  };
  execute(runtime()?, &sql, &params, None)
    .await
    .map_err(|e| {
      tracing::error!("日志清理结果未确认: {e:?}");
      AppError::ServiceUnavailable("日志清理结果未确认,请刷新核对".into())
    })?;
  Ok(Json(json!({"code":200,"msg":"Ok"})).into_response())
}
async fn access_delete(Json(input): Json<Value>) -> AppResult<Response> {
  let mut response = mutation(Some(input), false).await?;
  *response.status_mut() = StatusCode::CREATED;
  Ok(response)
}
async fn error_delete(Json(input): Json<Value>) -> AppResult<Response> {
  let mut response = mutation(Some(input), true).await?;
  *response.status_mut() = StatusCode::CREATED;
  Ok(response)
}
async fn access_clear() -> AppResult<Response> {
  mutation(None, false).await
}
async fn error_clear() -> AppResult<Response> {
  mutation(None, true).await
}
async fn ingest(State(state): State<AppState>, req: Request) -> AppResult<Response> {
  let _r = runtime()?;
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
  let key = redis_keys::observability_client_throttle(&ip);
  let count:i64=state.redis.eval("local n=redis.call('INCR',KEYS[1]);if n==1 then redis.call('EXPIRE',KEYS[1],60) end;return n",vec![key],Vec::<String>::new()).await.map_err(|e|AppError::Cache(e.to_string()))?;
  if count > 30 {
    return Ok(
      (
        StatusCode::TOO_MANY_REQUESTS,
        Json(json!({"code":429,"msg":"请求过于频繁"})),
      )
        .into_response(),
    );
  };
  let ua = req
    .headers()
    .get("user-agent")
    .and_then(|v| v.to_str().ok())
    .unwrap_or("")
    .to_owned();
  let bytes = match axum::body::to_bytes(req.into_body(), 512 * 1024).await {
    Ok(v) => v,
    Err(_) => {
      return Ok(
        (
          StatusCode::PAYLOAD_TOO_LARGE,
          Json(json!({"code":413,"msg":"请求体过大"})),
        )
          .into_response(),
      );
    }
  };
  let input: Value = serde_json::from_slice(&bytes).map_err(|_| invalid("参数格式错误"))?;
  let events = input["events"]
    .as_array()
    .filter(|v| v.len() <= 20)
    .ok_or_else(|| invalid("events须为不超过20条的数组"))?;
  for event in events {
    if !event.is_object() {
      return Err(invalid("错误事件须为对象"));
    };
    for (key, max) in [
      ("eventId", 128),
      ("type", 64),
      ("message", 4000),
      ("stack", 12000),
      ("path", 1024),
      ("route", 256),
      ("method", 16),
      ("traceId", 128),
      ("clientRequestId", 128),
      ("release", 128),
      ("sessionId", 128),
      ("userAgent", 512),
    ] {
      if let Some(v) = event.get(key).filter(|v| !v.is_null()) {
        if !v.is_string() || v.as_str().unwrap().chars().count() > max {
          return Err(invalid(&format!("events.{key}无效")));
        }
      }
    }
    if !Regex::new(r"^([A-Za-z0-9][A-Za-z0-9:_-]*)?$")
      .unwrap()
      .is_match(&text(event, "eventId"))
    {
      return Err(invalid("events.eventId无效"));
    };
    for (key, max) in [
      ("occurredAt", 4102444800000_i64),
      ("status", 65535),
      ("code", 65535),
      ("durationMs", u32::MAX as i64),
    ] {
      if let Some(v) = event.get(key).filter(|v| !v.is_null()) {
        if v.as_i64().filter(|n| *n >= 0 && *n <= max).is_none() {
          return Err(invalid(&format!("events.{key}无效")));
        }
      }
    }
    if let Some(metadata) = event.get("metadata").filter(|v| !v.is_null()) {
      if !metadata.is_object() || metadata.to_string().len() > 4000 {
        return Err(invalid("events.metadata无效"));
      }
    }
  }
  let pipe = state.redis.next().pipeline();
  let mut command_indices = HashMap::new();
  for (index, event) in events.iter().enumerate() {
    let id = text(event, "eventId");
    let identity = if !id.is_empty() {
      Some(format!("id\n{id}"))
    } else if !text(event, "clientRequestId").is_empty() {
      Some(format!(
        "request\n{}\n{}\n{}\n{}\n{}",
        text(event, "sessionId"),
        text(event, "clientRequestId"),
        text(event, "type"),
        text(event, "path"),
        number(event, "status")
      ))
    } else {
      None
    };
    if let Some(identity) = identity {
      command_indices.insert(index, command_indices.len());
      pipe
        .set::<(), _, _>(
          redis_keys::observability_client_event(&sha(&identity)),
          "1",
          Some(Expiration::EX(8 * 86400)),
          Some(SetOptions::NX),
          false,
        )
        .await
        .map_err(|e| AppError::Cache(e.to_string()))?;
    }
  }
  let results: Vec<Option<String>> = if command_indices.is_empty() {
    Vec::new()
  } else {
    pipe
      .all()
      .await
      .map_err(|e| AppError::Cache(e.to_string()))?
  };
  let mut accepted = Vec::new();
  for (index, event) in events.iter().enumerate() {
    let id = text(event, "eventId");
    let fresh = command_indices
      .get(&index)
      .is_none_or(|command| results[*command].is_some());
    if fresh {
      let kind = text(event, "type");
      let mut row = error_row(
        "frontend",
        "browser",
        if kind.is_empty() {
          "runtime_error"
        } else {
          &kind
        },
        &text(event, "message"),
      );
      if !id.is_empty() {
        row["event_id"] = json!(id)
      };
      for (a, b, max) in [
        ("stack", "stack", 12000),
        ("method", "method", 16),
        ("route", "route", 256),
        ("trace_id", "traceId", 128),
        ("client_request_id", "clientRequestId", 128),
        ("release", "release", 128),
        ("session_id", "sessionId", 128),
      ] {
        row[a] = json!(cap(&text(event, b), max))
      }
      row["path"] = json!(path_only(&text(event, "path")));
      row["status_code"] = json!(number(event, "status"));
      row["business_code"] = json!(number(event, "code"));
      row["duration_ms"] = json!(number(event, "durationMs"));
      row["client_ip"] = json!(cap(&ip, 128));
      let user_agent = text(event, "userAgent");
      row["user_agent"] = json!(cap(
        if user_agent.is_empty() {
          &ua
        } else {
          &user_agent
        },
        512
      ));
      let app = event["metadata"]["app"].as_str().unwrap_or("");
      row["app"] = json!(if ["admin", "client"].contains(&app) {
        app
      } else {
        ""
      });
      if !event["metadata"].is_null() {
        row["metadata"] = json!(event["metadata"].to_string())
      };
      if event.get("occurredAt").is_some_and(|v| !v.is_null()) {
        row["occurred_at"] = json!(
          chrono::DateTime::from_timestamp_millis(number(event, "occurredAt"))
            .unwrap()
            .to_rfc3339_opts(chrono::SecondsFormat::Millis, true)
        )
      };
      enqueue("mon_error_log", row)
    };
    if !id.is_empty() {
      accepted.push(id)
    }
  }
  Ok(
    (
      StatusCode::ACCEPTED,
      Json(
        json!({"code":200,"msg":"Ok","data":{"accepted":events.len(),"acceptedEventIds":accepted}}),
      ),
    )
      .into_response(),
  )
}
pub fn routes(state: AppState) -> Router {
  let meta = |p: &str| {
    Extension(RouteMetadata {
      required_perms: Some(perm(p)),
      ..Default::default()
    })
  };
  Router::new()
    .merge(
      Router::new()
        .route("/monitor/api-access/logs", get(access_list))
        .route_layer(meta("monitor:api_access:list")),
    )
    .merge(
      Router::new()
        .route("/monitor/api-access/config", get(get_config))
        .route_layer(meta("monitor:api_access:list")),
    )
    .merge(
      Router::new()
        .route(
          "/monitor/api-access/config",
          axum::routing::put(save_config),
        )
        .route_layer(meta("monitor:api_access:edit")),
    )
    .merge(
      Router::new()
        .route("/monitor/api-access/logs/batch-delete", post(access_delete))
        .route("/monitor/api-access/logs", delete(access_clear))
        .route_layer(meta("monitor:api_access:edit")),
    )
    .merge(
      Router::new()
        .route("/monitor/errors/logs", get(error_list))
        .route_layer(meta("monitor:errors:list")),
    )
    .merge(
      Router::new()
        .route("/monitor/errors/logs/batch-delete", post(error_delete))
        .route("/monitor/errors/logs", delete(error_clear))
        .route_layer(meta("monitor:errors:edit")),
    )
    .with_state(state)
}
pub fn public_routes(state: AppState) -> Router {
  Router::new()
    .route("/monitor/errors/client-events", post(ingest))
    .route_layer(Extension(public()))
    .with_state(state)
}

fn matched_route(route: &str) -> String {
  strip_prefix(route)
    .split('/')
    .map(|p| {
      if p.starts_with("{*") {
        "*"
      } else if p.starts_with('{') || p.starts_with(':') {
        ":id"
      } else {
        p
      }
    })
    .collect::<Vec<_>>()
    .join("/")
}

#[cfg(test)]
mod tests {
  use super::*;
  use tower::ServiceExt;
  #[test]
  fn shared_policy_and_fingerprint() {
    assert!(wildcard("/system/*", "/system/user/list"));
    assert!(!wildcard("/system/*", "/client/list"));
    assert_eq!(matched_route("/api-rust/nodes/{node_id}"), "/nodes/:id");
    assert_eq!(classify("api_error", 200, 601, "denied"), "access");
    assert_eq!(classify("api_error", 503, 503, "offline"), "environment");
    assert_eq!(
      classify("layout_warning", 0, 0, "ResizeObserver loop"),
      "layout"
    );
    let mut first = error_row("backend", "rust", "api_error", "failed (trace: first)");
    first["method"] = json!("get");
    first["path"] = json!("/api/nodes/12");
    first["status_code"] = json!(500);
    first["business_code"] = json!(500);
    first["stack"] = json!("Error\n at sameHandler");
    let mut second = first.clone();
    second["path"] = json!("/api-go/nodes/99");
    second["message"] = json!("failed (trace: second)");
    assert_eq!(fingerprint(&first), fingerprint(&second));
    let mut config = Config::default();
    config.threshold_ms = 0;
    assert!(validate_config(&mut config).is_err());
  }
  #[tokio::test]
  async fn isolated_storage_and_streams() {
    let Ok(url) = std::env::var("OBSERVABILITY_RUST_MYSQL_URL") else {
      return;
    };
    assert!(url.contains("observability_test"));
    let config = Arc::new(qadmin_core::config::AppConfig::from_env());
    assert_eq!(
      config.clickhouse.as_ref().unwrap().database,
      "observability_test"
    );
    let db = sea_orm::Database::connect(url).await.unwrap();
    let redis = qadmin_infra::cache::init_redis(&config.redis)
      .await
      .unwrap();
    let state = AppState {
      db: db.clone(),
      db_admin: db.clone(),
      db_client: db.clone(),
      db_cron: db.clone(),
      redis,
      config,
      effective_pool_sizes: qadmin_infra::app_state::EffectivePoolSizes {
        default: 1,
        admin: 1,
        client: 1,
        cron: 1,
      },
    };
    initialize(state.clone()).await;
    state
      .redis
      .set::<(), _, _>(
        redis_keys::admin_permissions(909),
        serde_json::to_string(&vec!["monitor:api_access:list", "monitor:errors:list"]).unwrap(),
        None,
        None,
        false,
      )
      .await
      .unwrap();
    let protected = Router::new()
      .nest("/api-rust", routes(state.clone()))
      .layer(axum::middleware::from_fn_with_state(
        state.clone(),
        qadmin_middleware::permission_guard::permission_guard_middleware,
      ))
      .layer(axum::middleware::from_fn(
        |mut req: Request, next: Next| async move {
          req.extensions_mut().insert(qadmin_core::auth::CurrentUser {
            user_id: 909,
            tenant_id: 0,
          });
          next.run(req).await
        },
      ));
    let allowed = protected
      .clone()
      .oneshot(
        axum::http::Request::builder()
          .uri("/api-rust/monitor/api-access/config")
          .body(Body::empty())
          .unwrap(),
      )
      .await
      .unwrap();
    let bytes = axum::body::to_bytes(allowed.into_body(), 10000)
      .await
      .unwrap();
    let result: Value = serde_json::from_slice(&bytes).unwrap();
    assert_eq!(result["code"], 200);
    let denied = protected
      .oneshot(
        axum::http::Request::builder()
          .method("DELETE")
          .uri("/api-rust/monitor/errors/logs")
          .body(Body::empty())
          .unwrap(),
      )
      .await
      .unwrap();
    let bytes = axum::body::to_bytes(denied.into_body(), 10000)
      .await
      .unwrap();
    let result: Value = serde_json::from_slice(&bytes).unwrap();
    assert_ne!(result["code"], 200);
    let router = Router::new()
      .route(
        "/api-rust/fixture-rust/failure",
        get(|| async { AppError::Internal("original rust failure".into()) }),
      )
      .route(
        "/api-rust/fixture-rust/stream",
        get(|| async { ([("content-type", "text/event-stream")], "data: first\n\n") }),
      )
      .layer(axum::middleware::from_fn(capture));
    for path in ["failure", "stream"] {
      let response = router
        .clone()
        .oneshot(
          axum::http::Request::builder()
            .uri(format!("/api-rust/fixture-rust/{path}"))
            .header("X-Request-Id", "rust-fixture-trace")
            .body(Body::empty())
            .unwrap(),
        )
        .await
        .unwrap();
      assert_eq!(response.headers()["X-Request-Id"], "rust-fixture-trace");
      let bytes = axum::body::to_bytes(response.into_body(), 10000)
        .await
        .unwrap();
      assert!(!bytes.is_empty());
    }
    let r = runtime().unwrap();
    flush(r).await;
    tokio::time::sleep(Duration::from_millis(10)).await;
    let mut q = HashMap::new();
    q.insert("path".into(), "/fixture-rust".into());
    q.insert("runtime".into(), "rust".into());
    q.insert("pageSize".into(), "1".into());
    for sort in ["time", "duration"] {
      q.insert("sort".into(), sort.into());
      q.remove("cursor");
      q.remove("endTime");
      let response = list(q.clone(), false).await.unwrap();
      let bytes = axum::body::to_bytes(response.into_body(), 100000)
        .await
        .unwrap();
      let first: Value = serde_json::from_slice(&bytes).unwrap();
      assert_eq!(first["data"]["total"], 2);
      assert_eq!(first["data"]["rows"].as_array().unwrap().len(), 1);
      q.insert(
        "cursor".into(),
        first["data"]["nextCursor"].as_str().unwrap().into(),
      );
      q.insert(
        "endTime".into(),
        first["data"]["endTime"].as_str().unwrap().into(),
      );
      let next = list(q.clone(), false).await.unwrap();
      let bytes = axum::body::to_bytes(next.into_body(), 100000)
        .await
        .unwrap();
      let second: Value = serde_json::from_slice(&bytes).unwrap();
      assert_ne!(
        first["data"]["rows"][0]["event_id"],
        second["data"]["rows"][0]["event_id"]
      )
    }
    let rows = query(
      r,
      "SELECT * FROM mon_error_log WHERE runtime='rust' AND path LIKE '%fixture-rust%'",
      &[],
    )
    .await
    .unwrap();
    assert!(
      rows
        .iter()
        .any(|row| text(row, "message").contains("original rust failure")
          && !text(row, "stack").is_empty())
    );
    let rows = query(
      r,
      "SELECT * FROM mon_api_access_log WHERE runtime='rust' AND path LIKE '%fixture-rust/stream'",
      &[],
    )
    .await
    .unwrap();
    assert_eq!(rows[0]["exemption"], "stream");
    let mut error_query = HashMap::new();
    error_query.insert("runtime".into(), "rust".into());
    error_query.insert("path".into(), "fixture-rust".into());
    error_query.insert("limit".into(), "1".into());
    let response = list(error_query, true).await.unwrap();
    let bytes = axum::body::to_bytes(response.into_body(), 100000)
      .await
      .unwrap();
    let result: Value = serde_json::from_slice(&bytes).unwrap();
    let selected_error = &result["data"]["rows"][0];
    assert_eq!(selected_error["category"], "application");
    assert_eq!(text(selected_error, "fingerprint").len(), 32);
    mutation(Some(json!({"records":[{"timestamp":number(selected_error,"timestamp"),"eventId":text(selected_error,"event_id"),"fingerprint":text(selected_error,"fingerprint")}]})),true).await.unwrap();
    let input = json!({"events":[{"eventId":"rust-browser-replay","type":"vue_error","message":"Rust browser fixture","metadata":{"app":"client"}}]});
    for _ in 0..2 {
      let req = axum::http::Request::builder()
        .uri("/monitor/errors/client-events")
        .body(Body::from(input.to_string()))
        .unwrap();
      let response = ingest(State(state.clone()), req).await.unwrap();
      assert_eq!(response.status(), StatusCode::ACCEPTED)
    }
    flush(r).await;
    let rows = query(
      r,
      "SELECT count() AS total FROM mon_error_log WHERE event_id='rust-browser-replay'",
      &[],
    )
    .await
    .unwrap();
    assert_eq!(number(&rows[0], "total"), 1);
    let mut bad = HashMap::new();
    bad.insert("cursor".into(), "invalid".into());
    assert!(list(bad, false).await.is_err());
    let selected=query(r,"SELECT toUnixTimestamp64Milli(event_time) AS timestamp,event_id FROM mon_api_access_log WHERE runtime='rust' AND path LIKE '%fixture-rust%' LIMIT 1",&[]).await.unwrap();
    mutation(Some(json!({"records":[{"timestamp":number(&selected[0],"timestamp"),"eventId":text(&selected[0],"event_id")}]})),false).await.unwrap();
    shutdown().await;
  }
}
