//! Native browser performance collector. Go/Nest/Rust share the CH snapshot protocol.
use axum::{
  Extension, Json, Router,
  extract::{Query, Request, State},
  http::{HeaderMap, StatusCode},
  middleware::Next,
  response::{IntoResponse, Response},
  routing::{get, post, put},
};
use chrono::{TimeZone, Utc};
use fred::prelude::*;
use qadmin_core::{
  auth::{CurrentUser, RouteMetadata, perm, public},
  error::{AppError, AppResult},
};
use qadmin_infra::app_state::AppState;
use sea_orm::{ActiveValue::Set, QueryFilter, entity::prelude::*};
use serde_json::{Value, json};
use sha2::{Digest, Sha256};
use std::{
  collections::BTreeMap,
  sync::{Arc, OnceLock},
  time::Duration,
};
use uuid::Uuid;
#[path = "frontend_observability_rules.rs"]
pub mod rules;
#[path = "frontend_observability_store.rs"]
mod store;
use rules::{Config, invalid};
use store::{Runtime, eval, events, filters, insert, num, params, query, redis, string, summary};

fn key(s: &str) -> String {
  format!(
    "{}{s}",
    qadmin_core::redis_keys::FRONTEND_OBSERVABILITY_PREFIX
  )
}
const DIMENSIONS: &[&str] = &[
  "project",
  "app",
  "environment",
  "release",
  "route",
  "action",
  "metric",
  "device",
  "browser",
  "page_size",
];
const BUCKET: &str =
  "if(value=0,0,1+toUInt32(floor(log(1+value*if(metric='CLS',1000,1))/log(1.01))))";
fn dims() -> String {
  DIMENSIONS
    .iter()
    .map(|v| format!("`{v}`"))
    .collect::<Vec<_>>()
    .join(",")
}
fn iso(ms: i64) -> String {
  Utc
    .timestamp_millis_opt(ms)
    .single()
    .unwrap()
    .to_rfc3339_opts(chrono::SecondsFormat::Millis, true)
}
fn digest(s: &str) -> String {
  format!("{:x}", Sha256::digest(s.as_bytes()))
}
static RUNTIME: OnceLock<Arc<Runtime>> = OnceLock::new();
fn runtime() -> AppResult<&'static Arc<Runtime>> {
  RUNTIME
    .get()
    .ok_or_else(|| AppError::ServiceUnavailable("前端监控未初始化".into()))
}

mod entity {
  use sea_orm::entity::prelude::*;
  #[derive(Clone, Debug, PartialEq, DeriveEntityModel)]
  #[sea_orm(table_name = "mon_frontend_config")]
  pub struct Model {
    #[sea_orm(primary_key, auto_increment = false)]
    pub id: u8,
    pub config: Json,
    pub create_time: Option<DateTime>,
    pub update_time: Option<DateTime>,
    pub create_by: String,
    pub update_by: String,
    pub remark: String,
  }
  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}
  impl ActiveModelBehavior for ActiveModel {}
}
async fn config(r: &Runtime) -> AppResult<Config> {
  let mut cached = r.config.lock().await;
  if let Some((at, c)) = &*cached {
    if Utc::now().timestamp_millis() - at < 10000 {
      return Ok(c.clone());
    }
  }
  let row = entity::Entity::find_by_id(1)
    .one(&r.state.db_admin)
    .await
    .map_err(|e| AppError::Database(e.to_string()))?;
  let c = match row {
    Some(row) => rules::config(row.config)?,
    None => Config::default(),
  };
  *cached = Some((Utc::now().timestamp_millis(), c.clone()));
  Ok(c)
}
fn platform(user: &CurrentUser) -> AppResult<()> {
  if user.tenant_id != 0 {
    return Err(AppError::Forbidden("仅平台管理员可查询前端性能".into()));
  }
  Ok(())
}
async fn get_config(Extension(user): Extension<CurrentUser>) -> AppResult<Json<Value>> {
  platform(&user)?;
  let r = runtime()?;
  *r.config.lock().await = None;
  Ok(Json(json!({"code":200,"data":config(r).await?})))
}
async fn save_config(
  Extension(user): Extension<CurrentUser>,
  Json(value): Json<Value>,
) -> AppResult<Json<Value>> {
  platform(&user)?;
  let r = runtime()?;
  let c = rules::config(value)?;
  let mut cached = r.config.lock().await;
  let now = Utc::now().naive_utc();
  let record = entity::Entity::find_by_id(1)
    .one(&r.state.db_admin)
    .await
    .map_err(|e| AppError::Database(e.to_string()))?;
  let m = entity::ActiveModel {
    id: Set(1),
    config: Set(json!(c)),
    update_time: Set(Some(now)),
    create_time: Set(record.and_then(|r| r.create_time).or(Some(now))),
    create_by: Set(String::new()),
    update_by: Set(String::new()),
    remark: Set(String::new()),
    ..Default::default()
  };
  entity::Entity::insert(m)
    .on_conflict(
      sea_orm::sea_query::OnConflict::column(entity::Column::Id)
        .update_columns([entity::Column::Config, entity::Column::UpdateTime])
        .to_owned(),
    )
    .exec(&r.state.db_admin)
    .await
    .map_err(|e| AppError::Database(e.to_string()))?;
  *cached = Some((Utc::now().timestamp_millis(), c.clone()));
  Ok(Json(json!({"code":200,"data":c})))
}
async fn get_summary(
  Extension(user): Extension<CurrentUser>,
  Query(input): Query<BTreeMap<String, String>>,
) -> AppResult<Json<Value>> {
  platform(&user)?;
  let q = rules::Query::parse(input)?;
  Ok(Json(
    json!({"code":200,"data":summary(runtime()?,&q).await?}),
  ))
}
async fn get_events(
  Extension(user): Extension<CurrentUser>,
  Query(input): Query<BTreeMap<String, String>>,
) -> AppResult<Json<Value>> {
  platform(&user)?;
  let q = rules::Query::parse(input)?;
  Ok(Json(
    json!({"code":200,"data":events(runtime()?,&q).await?}),
  ))
}
fn header<'a>(headers: &'a HeaderMap, name: &str) -> &'a str {
  headers
    .get(name)
    .and_then(|v| v.to_str().ok())
    .unwrap_or("")
}
fn own_origin(req: &Request) -> String {
  let peer = req
    .extensions()
    .get::<axum::extract::ConnectInfo<std::net::SocketAddr>>();
  let forwarded = peer.is_some_and(|peer| peer.0.ip().is_loopback()).then(|| {
    header(req.headers(), "x-forwarded-proto")
      .split(',')
      .next()
      .unwrap_or("")
      .trim()
  });
  let scheme = forwarded
    .filter(|s| ["http", "https"].contains(s))
    .unwrap_or_else(|| req.uri().scheme_str().unwrap_or("http"));
  format!("{scheme}://{}", header(req.headers(), "host"))
}
pub async fn cors(req: Request, next: Next) -> Response {
  if !req.uri().path().ends_with("/monitor/frontend/events")
    || !["POST", "OPTIONS"].contains(&req.method().as_str())
  {
    return next.run(req).await;
  }
  let request_origin = header(req.headers(), "origin").to_owned();
  let own = own_origin(&req);
  let origin_value = req.headers().get("origin").cloned();
  let c = match runtime() {
    Ok(r) => config(r).await,
    Err(e) => Err(e),
  };
  let c = match c {
    Ok(c) => c,
    Err(e) => return e.into_response(),
  };
  if !c
    .projects
    .iter()
    .any(|p| rules::origin_allowed(&c, &p.id, &request_origin, &own))
  {
    return (
      StatusCode::FORBIDDEN,
      Json(json!({"code":403,"msg":"来源未开启前端性能采集"})),
    )
      .into_response();
  }
  let mut res = if req.method() == axum::http::Method::OPTIONS {
    StatusCode::NO_CONTENT.into_response()
  } else {
    next.run(req).await
  };
  if let Some(o) = origin_value {
    res.headers_mut().insert("access-control-allow-origin", o);
  }
  res.headers_mut().insert("vary", "Origin".parse().unwrap());
  res.headers_mut().insert(
    "access-control-allow-methods",
    "POST, OPTIONS".parse().unwrap(),
  );
  res.headers_mut().insert(
    "access-control-allow-headers",
    "Content-Type".parse().unwrap(),
  );
  res
    .headers_mut()
    .insert("access-control-max-age", "600".parse().unwrap());
  res
}
async fn ingest(State(state): State<AppState>, req: Request) -> AppResult<Response> {
  let r = runtime()?;
  let request_origin = header(req.headers(), "origin").to_owned();
  let own = own_origin(&req);
  if header(req.headers(), "content-type")
    .split(';')
    .next()
    .unwrap_or("")
    .trim()
    .to_ascii_lowercase()
    != "application/json"
  {
    return Ok(
      (
        StatusCode::UNSUPPORTED_MEDIA_TYPE,
        Json(json!({"code":415,"msg":"需要JSON"})),
      )
        .into_response(),
    );
  }
  let peer = req
    .extensions()
    .get::<axum::extract::ConnectInfo<std::net::SocketAddr>>();
  let ip = if peer.is_some_and(|peer| peer.0.ip().is_loopback()) {
    header(req.headers(), "x-forwarded-for")
      .split(',')
      .next()
      .unwrap_or("")
      .trim()
      .to_owned()
  } else {
    peer.map(|peer| peer.0.ip().to_string()).unwrap_or_default()
  };
  let rate = eval(
    r,
    "local n=redis.call('INCR',KEYS[1]);if n==1 then redis.call('EXPIRE',KEYS[1],60) end;return n",
    vec![key(&format!("ingest:{}", digest(&ip)))],
    vec![],
  )
  .await?;
  if rate > 120 {
    return Ok(
      (
        StatusCode::TOO_MANY_REQUESTS,
        Json(json!({"code":429,"msg":"上报频率过高"})),
      )
        .into_response(),
    );
  }
  let body = match axum::body::to_bytes(req.into_body(), 65536).await {
    Ok(b) => b,
    Err(_) => {
      return Ok(
        (
          StatusCode::PAYLOAD_TOO_LARGE,
          Json(json!({"code":413,"msg":"上报超过64KiB"})),
        )
          .into_response(),
      );
    }
  };
  let batch = rules::batch(
    serde_json::from_slice(&body).map_err(|_| invalid("JSON无效"))?,
    Utc::now().timestamp_millis(),
  )?;
  if !rules::origin_allowed(
    &config(r).await?,
    string(&batch, "project"),
    &request_origin,
    &own,
  ) {
    return Err(AppError::Forbidden("此项目或来源未开启前端性能采集".into()));
  }
  let mut rows = vec![];
  let mut hours = std::collections::BTreeSet::new();
  for e in batch["events"].as_array().unwrap() {
    hours.insert(((num(e, "occurredAt") as i64 / 3600000) * 3600).to_string());
    rows.push(json!({"occurred_at":iso(num(e,"occurredAt")as i64),"updated_at":e["updatedAt"],"id":e["id"],"project":batch["project"],"app":batch["app"],"environment":batch["environment"],"release":batch["release"],"session_id":batch["sessionId"],"metric":e["metric"],"value":e["value"],"sample_class":e["sampleClass"],"sample_rate":e["sampleRate"],"route":e["route"],"action":e["action"],"device":e["device"],"browser":e["browser"],"page_size":e["pageSize"],"status":e["status"],"request_id":e["requestId"],"trace_id":e["traceId"],"payload":e.to_string()}))
  }
  insert(r, "mon_frontend_event", &rows).await?;
  eval(r,"local t=redis.call('TIME'); local now=tonumber(t[1])*1000+math.floor(tonumber(t[2])/1000); local revision=math.max(now,tonumber(redis.call('GET',KEYS[2]) or '0')+1); redis.call('SET',KEYS[2],revision); for i=1,#ARGV do redis.call('ZADD',KEYS[1],revision,ARGV[i]) end; return revision",vec![key("dirty"),key("revision")],hours.into_iter().collect()).await?;
  let _ = state;
  Ok(Json(json!({"code":200,"data":{"accepted":rows.len()}})).into_response())
}
async fn get_alerts(
  Extension(user): Extension<CurrentUser>,
  Query(input): Query<BTreeMap<String, String>>,
) -> AppResult<Json<Value>> {
  platform(&user)?;
  let q = rules::Query::parse(input)?;
  Ok(Json(
    json!({"code":200,"data":store::alert_list(runtime()?,&q).await?}),
  ))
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
        .route("/monitor/frontend/config", get(get_config))
        .route("/monitor/frontend/summary", get(get_summary))
        .route("/monitor/frontend/events", get(get_events))
        .route("/monitor/frontend/alerts", get(get_alerts))
        // Metadata must wrap this guard; outer app middleware can run before route extensions.
        .route_layer(axum::middleware::from_fn_with_state(
          state.clone(),
          qadmin_middleware::permission_guard::permission_guard_middleware,
        ))
        .route_layer(meta("monitor:frontend:list")),
    )
    .merge(
      Router::new()
        .route("/monitor/frontend/config", put(save_config))
        .route_layer(axum::middleware::from_fn_with_state(
          state.clone(),
          qadmin_middleware::permission_guard::permission_guard_middleware,
        ))
        .route_layer(meta("monitor:frontend:edit")),
    )
    .with_state(state)
}
pub fn public_routes(state: AppState) -> Router {
  Router::new()
    .route("/monitor/frontend/events", post(ingest))
    .route_layer(Extension(public()))
    .with_state(state)
}
pub async fn initialize(state: AppState) {
  let client = reqwest::Client::builder()
    .timeout(Duration::from_secs(8))
    .build()
    .expect("HTTP client");
  let r = Arc::new(Runtime {
    state,
    client,
    config: tokio::sync::Mutex::new(None),
    stop: tokio::sync::Notify::new(),
    task: std::sync::Mutex::new(None),
  });
  if RUNTIME.set(r.clone()).is_err() {
    return;
  }
  if r.state.config.app.disable_cron {
    return;
  }
  let worker = r.clone();
  let handle = tokio::spawn(async move {
    let mut interval = tokio::time::interval(Duration::from_secs(10));
    interval.tick().await;
    loop {
      tokio::select! {_=worker.stop.notified()=>break,_=interval.tick()=>if let Err(e)=maintain(&worker).await{tracing::error!("前端性能维护失败: {e:?}")}}
    }
  });
  *r.task.lock().unwrap() = Some(handle);
}
pub async fn shutdown() {
  if let Some(r) = RUNTIME.get() {
    r.stop.notify_one();
    let task = r.task.lock().unwrap().take();
    if let Some(h) = task {
      let _ = h.await;
    }
  }
}

async fn maintain(r: &Runtime) -> AppResult<()> {
  let token = Uuid::new_v4().to_string();
  if redis(
    r,
    "lease",
    vec![
      "SET".into(),
      token.clone(),
      "EX".into(),
      "60".into(),
      "NX".into(),
    ],
  )
  .await?
    != json!("OK")
  {
    return Ok(());
  }
  let result = async {
    prune_coordination(r).await?;
    if let Err(e) = rebuild(r).await {
      tracing::error!("前端性能重建小时失败: {e:?}")
    };
    if redis(r, "lease", vec!["GET".into()]).await? == json!(token) {
      publish_alerts(r, &token).await?;
    }
    if redis(r, "lease", vec!["GET".into()]).await? == json!(token) {
      cleanup(r).await?;
    }
    Ok(())
  }
  .await;
  eval(
    r,
    "if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('DEL',KEYS[1]) end return 0",
    vec![key("lease")],
    vec![token],
  )
  .await?;
  result
}

async fn prune_coordination(r: &Runtime) -> AppResult<()> {
  let now = Utc::now().timestamp();
  for suffix in ["rollup_errors", "alert_states"] {
    let values = redis(r, suffix, vec!["HGETALL".into()]).await?;
    let mut fields: Vec<(String, i64)> = values
      .as_array()
      .unwrap_or(&vec![])
      .chunks(2)
      .filter(|p| p.len() == 2)
      .map(|p| {
        let field = p[0].as_str().unwrap_or("").to_owned();
        let at = if suffix == "rollup_errors" {
          field.parse().unwrap_or(0)
        } else {
          p[1]
            .as_str()
            .unwrap_or("")
            .rsplit(':')
            .next()
            .unwrap_or("")
            .parse()
            .unwrap_or(0)
        };
        (field, at)
      })
      .collect();
    fields.sort_by_key(|f| f.1);
    let extra = fields.len().saturating_sub(9000);
    let delete: Vec<String> = fields
      .into_iter()
      .enumerate()
      .filter(|(i, f)| f.1 < now - 31 * 86400 || *i < extra)
      .map(|(_, f)| f.0)
      .collect();
    if !delete.is_empty() {
      let mut args = vec!["HDEL".into()];
      args.extend(delete);
      redis(r, suffix, args).await?;
    }
  }
  Ok(())
}
async fn rebuild(r: &Runtime) -> AppResult<()> {
  let pending = redis(
    r,
    "dirty",
    vec![
      "ZRANGE".into(),
      "0".into(),
      "1023".into(),
      "WITHSCORES".into(),
    ],
  )
  .await?;
  let now = Utc::now().timestamp();
  let mut selected = None;
  for pair in pending.as_array().unwrap_or(&vec![]).chunks(2) {
    if pair.len() != 2 {
      continue;
    }
    let hour = pair[0].as_str().unwrap_or("");
    let retry = redis(r, "retry", vec!["ZSCORE".into(), hour.into()]).await?;
    if store::scalar(&retry)
      .parse::<f64>()
      .ok()
      .map(|v| v as i64)
      .unwrap_or(0)
      <= now
    {
      selected = Some((hour.to_owned(), store::scalar(&pair[1])));
      break;
    }
  }
  let Some((hour, revision)) = selected else {
    return Ok(());
  };
  let h = hour.parse::<i64>().map_err(|_| invalid("小时标记无效"))?;
  if h < now - 30 * 86400 {
    redis(
      r,
      "rollup_errors",
      vec![
        "HSET".into(),
        hour.clone(),
        "明细已超出30天保留期,无法重建".into(),
      ],
    )
    .await?;
    redis(r, "dirty", vec!["ZREM".into(), hour.clone()]).await?;
    redis(r, "retry", vec!["ZREM".into(), hour]).await?;
    return Ok(());
  }
  match rebuild_hour(r, h, &revision).await {
    Ok(()) => {
      redis(r, "retry", vec!["ZREM".into(), hour.clone()]).await?;
      redis(r, "rollup_errors", vec!["HDEL".into(), hour]).await?;
      Ok(())
    }
    Err(e) => {
      redis(
        r,
        "retry",
        vec!["ZADD".into(), (now + 60).to_string(), hour.clone()],
      )
      .await?;
      redis(
        r,
        "rollup_errors",
        vec![
          "HSET".into(),
          hour,
          e.to_string().chars().take(256).collect(),
        ],
      )
      .await?;
      redis(
        r,
        "rollup_errors",
        vec!["EXPIRE".into(), (31 * 86400).to_string()],
      )
      .await?;
      Err(e)
    }
  }
}
async fn rebuild_hour(r: &Runtime, hour: i64, revision: &str) -> AppResult<()> {
  let sql = format!(
    "SELECT {},{} AS bucket,count() AS n,countIf(metric='http' AND (status=0 OR status>=400 OR JSONExtractString(payload,'attribution','phase')='error')) AS failures,max(value) AS maximum FROM mon_frontend_event FINAL WHERE occurred_at>=toDateTime({{hour:UInt32}},'UTC') AND occurred_at<toDateTime({{end:UInt32}},'UTC') AND sample_class='baseline' GROUP BY {},bucket LIMIT 100001",
    dims(),
    BUCKET,
    dims()
  );
  let rows = query(
    r,
    &sql,
    &params(&[
      ("hour", hour.to_string()),
      ("end", (hour + 3600).to_string()),
    ]),
  )
  .await?;
  if rows.len() > 100000 {
    return Err(invalid("单小时超过100000个直方图分桶"));
  }
  let mut groups: BTreeMap<String, Value> = BTreeMap::new();
  for row in rows {
    let id = DIMENSIONS
      .iter()
      .map(|k| row[*k].to_string())
      .collect::<Vec<_>>()
      .join("\0");
    let g=groups.entry(id).or_insert_with(||{let mut g=json!({"hour":iso(hour*1000),"revision":revision.parse::<u64>().unwrap_or(0),"count":0,"error_count":0,"maximum":0.0,"buckets":[],"counts":[]});for k in DIMENSIONS{g[*k]=row[*k].clone()}g});
    g["count"] = json!(num(g, "count") as u64 + num(&row, "n") as u64);
    g["error_count"] = json!(num(g, "error_count") as u64 + num(&row, "failures") as u64);
    g["maximum"] = json!(num(g, "maximum").max(num(&row, "maximum")));
    g["buckets"]
      .as_array_mut()
      .unwrap()
      .push(json!(num(&row, "bucket") as u32));
    g["counts"]
      .as_array_mut()
      .unwrap()
      .push(json!(num(&row, "n") as u64));
  }
  let groups: Vec<Value> = groups.into_values().collect();
  if groups.len() > 10000 || serde_json::to_vec(&groups).unwrap().len() > 16 * 1024 * 1024 {
    return Err(invalid("单小时维度或快照过大"));
  }
  insert(r, "mon_frontend_hourly", &groups).await?;
  insert(r,"mon_frontend_hour_commit",&[json!({"hour":iso(hour*1000),"revision":revision.parse::<u64>().map_err(|_|invalid("版本无效"))?})]).await?;
  eval(r,"local current=redis.call('ZSCORE',KEYS[1],ARGV[1]); if current and tonumber(current)<=tonumber(ARGV[2]) then return redis.call('ZREM',KEYS[1],ARGV[1]) end return 0",vec![key("dirty")],vec![hour.to_string(),revision.into()]).await?;
  Ok(())
}
async fn cleanup(r: &Runtime) -> AppResult<()> {
  let round = (Utc::now().timestamp() / 3600).to_string();
  if redis(r, "cleanup_round", vec!["GET".into()]).await? == json!(round) {
    return Ok(());
  }
  redis(
    r,
    "cleanup_round",
    vec!["SET".into(), round, "EX".into(), "7200".into()],
  )
  .await?;
  let rows=query(r,"SELECT toUnixTimestamp(h.hour) AS bucketHour,c.revision AS committedRevision FROM mon_frontend_hourly AS h INNER JOIN (SELECT hour,revision FROM mon_frontend_hour_commit FINAL) AS c ON h.hour=c.hour WHERE h.revision<c.revision AND h.hour<toStartOfHour(now()) AND h.hour>=now()-INTERVAL 30 DAY GROUP BY h.hour,c.revision ORDER BY h.hour DESC LIMIT 24",&vec![]).await?;
  let mut p = vec![];
  let mut clauses = vec![];
  for (i, row) in rows.iter().enumerate() {
    p.push((format!("h{i}"), num(row, "bucketHour").to_string()));
    p.push((format!("r{i}"), num(row, "committedRevision").to_string()));
    clauses.push(format!(
      "(hour=toDateTime({{h{i}:UInt32}},'UTC') AND revision<{{r{i}:UInt64}})"
    ));
  }
  if !clauses.is_empty() {
    store::execute(
      r,
      &format!(
        "DELETE FROM mon_frontend_hourly WHERE {} SETTINGS lightweight_deletes_sync=0",
        clauses.join(" OR ")
      ),
      &p,
      None,
    )
    .await?;
  }
  Ok(())
}

async fn alerts(r: &Runtime, c: &Config, q: Option<&rules::Query>) -> AppResult<Vec<Value>> {
  if !c.enabled || !c.alerts.enabled {
    return Ok(vec![]);
  }
  let width = c.alerts.window_minutes as i64 * 60;
  let end = Utc::now().timestamp() / width * width;
  let mut p = params(&[
    ("window", width.to_string()),
    ("end", end.to_string()),
    (
      "start",
      (end - width * c.alerts.consecutive_windows as i64).to_string(),
    ),
  ]);
  let filter = q
    .map(|q| filters(q, &mut p))
    .unwrap_or("environment='production'".into());
  let sql = format!(
    "SELECT project,app,environment,route,action,metric,page_size AS pageSize,intDiv(toUnixTimestamp(occurred_at),{{window:UInt32}})*{{window:UInt32}} AS window,{BUCKET} AS bucket,count() AS n,max(value) AS maximum FROM mon_frontend_event FINAL WHERE sample_class='baseline' AND occurred_at>=toDateTime({{start:UInt32}},'UTC') AND occurred_at<toDateTime({{end:UInt32}},'UTC') AND {filter} GROUP BY project,app,environment,route,action,metric,page_size,window,bucket LIMIT 100001"
  );
  let rows = query(r, &sql, &p).await?;
  if rows.len() > 100000 {
    return Err(invalid("告警窗口超过维度上限"));
  }
  let mut groups: BTreeMap<String, (Value, BTreeMap<i64, (Vec<(f64, f64)>, f64)>)> =
    BTreeMap::new();
  for row in rows {
    let metric = string(&row, "metric");
    let Some(threshold) = c.alerts.thresholds.get(metric) else {
      continue;
    };
    if !c
      .projects
      .iter()
      .any(|p| p.enabled && p.id == string(&row, "project"))
    {
      continue;
    }
    let id = alert_identity(&row);
    let (g, windows) = groups.entry(id).or_insert_with(|| {
      let mut g = row.clone();
      g["threshold"] = json!(threshold);
      (g, BTreeMap::new())
    });
    let w = windows
      .entry(num(&row, "window") as i64)
      .or_insert((vec![], 0.0));
    w.0.push((num(&row, "bucket"), num(&row, "n")));
    w.1 = w.1.max(num(&row, "maximum"));
    let _ = g;
  }
  let mut out = vec![];
  for (_, (mut row, windows)) in groups {
    if windows.len() != c.alerts.consecutive_windows as usize
      || windows
        .values()
        .any(|w| w.0.iter().map(|b| b.1).sum::<f64>() < c.alerts.min_samples as f64)
    {
      continue;
    }
    let values: Vec<f64> = windows
      .values()
      .map(|w| rules::quantile(&w.0, 0.75, w.1, string(&row, "metric")))
      .collect();
    let t = num(&row, "threshold");
    let state = if values.iter().all(|v| *v > t) {
      "breach"
    } else if values.iter().all(|v| *v <= t) {
      "healthy"
    } else {
      continue;
    };
    row["state"] = json!(state);
    row["p75"] = json!(values.into_iter().fold(0.0, f64::max));
    row["count"] = json!(
      windows
        .values()
        .flat_map(|w| w.0.iter())
        .map(|b| b.1)
        .sum::<f64>() as u64
    );
    row["windows"] = json!(c.alerts.consecutive_windows);
    row["windowEnd"] = json!(iso(end * 1000));
    for k in ["bucket", "window", "n", "maximum"] {
      row.as_object_mut().unwrap().remove(k);
    }
    out.push(row)
  }
  Ok(out)
}
fn alert_identity(row: &Value) -> String {
  ["project", "app", "environment", "route", "action", "metric"]
    .iter()
    .map(|k| string(row, k).to_owned())
    .chain(std::iter::once(num(row, "pageSize").to_string()))
    .collect::<Vec<_>>()
    .join("\0")
}
async fn publish_alerts(r: &Runtime, token: &str) -> AppResult<()> {
  store::publish_alerts(r, token).await
}

#[cfg(test)]
mod tests {
  use super::*;
  fn event() -> Value {
    let now = Utc::now().timestamp_millis();
    json!({"id":"vital-1","occurredAt":now,"updatedAt":now,"metric":"INP","value":200,"sampleClass":"baseline","sampleRate":0.1,"route":"/accounts/:id","device":"desktop","browser":"Chrome"})
  }
  fn batch() -> Value {
    json!({"project":"qadmin","app":"admin","environment":"production","release":"v1","sessionId":"session-1","events":[event()]})
  }
  #[test]
  fn frontend_input_boundaries() {
    let now = Utc::now().timestamp_millis();
    let good = rules::batch(batch(), now).unwrap();
    assert_eq!(good["events"][0]["pageSize"], 0);
    for (key, value) in [
      ("sampleClass", json!(["baseline"])),
      ("device", json!(["desktop"])),
      ("value", Value::Null),
      ("sampleRate", json!(0)),
      ("route", json!("/path?token=secret")),
      ("pageSize", json!(1001)),
      ("updatedAt", json!(now + 120000)),
      ("attribution", json!({"body":{"secret":"text"}})),
    ] {
      let mut b = batch();
      b["events"][0][key] = value;
      assert!(rules::batch(b, now).is_err(), "{key}");
    }
    let mut b = batch();
    b["events"] = json!(vec![event(); 51]);
    assert!(rules::batch(b, now).is_err());
    let mut b = batch();
    b["events"][0]["extraBody"] = json!("not permitted");
    assert!(
      rules::batch(b, now).unwrap()["events"][0]
        .get("extraBody")
        .is_none()
    );
  }
  #[test]
  fn frontend_config_and_origin_contract() {
    let c = Config::default();
    assert!(rules::origin_allowed(
      &c,
      "qadmin",
      "https://EXAMPLE.test:443",
      "https://example.test"
    ));
    assert!(!rules::origin_allowed(
      &c,
      "qadmin",
      "",
      "https://example.test"
    ));
    assert!(!rules::origin_allowed(
      &c,
      "unknown",
      "https://example.test",
      "https://example.test"
    ));
    let mut raw = json!(c);
    raw["alerts"]["thresholds"] = json!({});
    assert!(
      rules::config(raw.clone())
        .unwrap()
        .alerts
        .thresholds
        .is_empty()
    );
    raw["projects"][0]["origins"] = json!(["https://a.test", "https://b.test", "https://a.test"]);
    assert_eq!(
      rules::config(raw.clone()).unwrap().projects[0].origins,
      vec!["https://a.test", "https://b.test"]
    );
    raw["projects"][0]["origins"] = json!(["https://a.test/path"]);
    assert!(rules::config(raw).is_err());
  }
  #[test]
  fn frontend_query_bounds_and_filters() {
    let q = rules::Query::parse(BTreeMap::from([
      ("limit".into(), "1000".into()),
      ("pageSize".into(), "500".into()),
    ]))
    .unwrap();
    assert_eq!(q.limit, 1000);
    let mut p = vec![];
    assert!(filters(&q, &mut p).contains("page_size={pageSize:UInt16}"));
    assert_eq!(q.values["project"], "qadmin");
    for (key, value) in [
      ("limit", "1001"),
      ("pageSize", "1001"),
      ("page", "0"),
      ("hours", "4321"),
      ("order", "DROP"),
      ("device", "bot"),
      ("metric", "FID"),
      ("action", "bad action"),
    ] {
      assert!(
        rules::Query::parse(BTreeMap::from([(key.into(), value.into())])).is_err(),
        "{key}"
      )
    }
  }
  #[test]
  fn frontend_histogram_merges_populations() {
    let bucket = |v: f64| 1.0 + (v.ln_1p() / 1.01f64.ln()).floor();
    let bins = [(bucket(100.0), 99.0), (bucket(10000.0), 1.0)];
    let p = rules::quantile(&bins, 0.95, 10000.0, "INP");
    assert!((100.0..=101.01).contains(&p));
    assert_eq!(rules::quantile(&[(0.0, 20.0)], 0.75, 0.0, "CLS"), 0.0);
  }
  #[tokio::test]
  async fn frontend_nonplatform_requests_never_reach_storage() {
    let user = CurrentUser {
      user_id: 2,
      tenant_id: 2,
    };
    assert!(matches!(
      get_events(Extension(user.clone()), Query(BTreeMap::new())).await,
      Err(AppError::Forbidden(_))
    ));
    assert!(matches!(
      get_config(Extension(user)).await,
      Err(AppError::Forbidden(_))
    ));
  }
  #[test]
  fn frontend_proxy_protocol_only_trusts_loopback() {
    let mut req = Request::builder()
      .uri("/api/monitor/frontend/events")
      .header("host", "example.test")
      .header("x-forwarded-proto", "https")
      .body(axum::body::Body::empty())
      .unwrap();
    assert_eq!(own_origin(&req), "http://example.test");
    req.extensions_mut().insert(axum::extract::ConnectInfo(
      "127.0.0.1:4000".parse::<std::net::SocketAddr>().unwrap(),
    ));
    assert_eq!(own_origin(&req), "https://example.test");
  }
}

#[cfg(test)]
#[path = "frontend_observability_fixture.rs"]
mod fixture;
