//! Global API access and browser/backend error monitoring; shared Go/Nest tables and cursors.
mod capture;
mod handler;
mod storage;

pub use capture::capture;

use axum::{
  Extension, Router,
  routing::{delete, get, post},
};
use fred::prelude::*;
use qadmin_core::{
  auth::{RouteMetadata, perm, public},
  error::{AppError, AppResult},
  redis_keys,
};
use qadmin_infra::app_state::AppState;
use regex::Regex;
use serde::{Deserialize, Serialize};
use serde_json::Value;
use sha2::{Digest, Sha256};
use std::{
  collections::VecDeque,
  sync::{
    Arc, LazyLock, Mutex, OnceLock,
    atomic::{AtomicBool, AtomicI64, AtomicU64, Ordering},
  },
  time::Duration,
};

#[cfg(test)]
use axum::{
  body::Body,
  extract::{Request, State},
  http::StatusCode,
  middleware::Next,
};
#[cfg(test)]
use serde_json::json;
#[cfg(test)]
use std::collections::HashMap;

use capture::{error_row, strip_prefix, wildcard};
use handler::{
  access_clear, access_delete, access_list, error_clear, error_delete, error_list, get_config,
  ingest, save_config,
};
#[cfg(test)]
use handler::{list, mutation};
use storage::{flush, reload};
#[cfg(test)]
use storage::query;

mod sql {
  pub const CATEGORY_SQL: &str = "if(category != '', category, multiIf(error_type = 'layout_warning' OR startsWith(message, 'ResizeObserver loop'), 'layout', if(status_code >= 400, status_code, business_code) IN (408,502,503,504,521,522,523,524,525,526,529), 'environment', if(status_code >= 400, status_code, business_code) >= 400 AND if(status_code >= 400, status_code, business_code) < 500 OR if(status_code >= 400, status_code, business_code) = 601, 'access', error_type IN ('api_error','network_error','timeout_error') AND if(status_code >= 400, status_code, business_code) = 0, 'environment', 'application'))";
  pub const FINGERPRINT_SQL: &str = "if(event_id != '' AND NOT match(replaceRegexpAll(replaceRegexpAll(message,concat('[ ',char(9),char(10),char(13),']+'),' '),concat('^[',concat(char(9,10,11,12,13,32),unhex('c285c2a0e19a80e28080e28081e28082e28083e28084e28085e28086e28087e28088e28089e2808ae280a8e280a9e280afe2819fe38080efbbbf')),']+|[',concat(char(9,10,11,12,13,32),unhex('c285c2a0e19a80e28080e28081e28082e28083e28084e28085e28086e28087e28088e28089e2808ae280a8e280a9e280afe2819fe38080efbbbf')),']+$'),''),concat(' ?[(]trace: [A-Za-z0-9._:-]',char(123),'1,128',char(125),'[)]$')),fingerprint,substring(lower(hex(SHA256(concat(source,char(10),error_type,char(10),upper(method),char(10),arrayStringConcat(arrayMap(part -> if(match(part,'^[0-9]+$'),':id',part),splitByChar('/',replaceRegexpOne(path,'^/api(-go|-nest|-rust)?/','/'))),'/'),char(10),toString(status_code),char(10),toString(business_code),char(10),replaceRegexpOne(replaceRegexpAll(replaceRegexpAll(message,concat('[ ',char(9),char(10),char(13),']+'),' '),concat('^[',concat(char(9,10,11,12,13,32),unhex('c285c2a0e19a80e28080e28081e28082e28083e28084e28085e28086e28087e28088e28089e2808ae280a8e280a9e280afe2819fe38080efbbbf')),']+|[',concat(char(9,10,11,12,13,32),unhex('c285c2a0e19a80e28080e28081e28082e28083e28084e28085e28086e28087e28088e28089e2808ae280a8e280a9e280afe2819fe38080efbbbf')),']+$'),''),concat(' ?[(]trace: [A-Za-z0-9._:-]',char(123),'1,128',char(125),'[)]$'),''),char(10),arrayStringConcat(arrayMap((line,index) -> if(startsWith(stack,'goroutine '),if(index=1,'goroutine',replaceRegexpAll(line,'0x[0-9a-fA-F]+','0x...')),line),arraySlice(splitByChar(char(10),stack),1,5),arrayEnumerate(arraySlice(splitByChar(char(10),stack),1,5))),char(10)))))),1,32))";
}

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
