use axum::{
  Json,
  extract::{Query, Request, State},
  http::StatusCode,
  response::{IntoResponse, Response},
};
use base64::{Engine, engine::general_purpose::URL_SAFE_NO_PAD};
use fred::prelude::*;
use qadmin_core::{
  error::{AppError, AppResult},
  redis_keys,
};
use qadmin_infra::app_state::AppState;
use regex::Regex;
use sea_orm::{ConnectionTrait, DbBackend, Statement};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::{
  collections::HashMap,
  sync::LazyLock,
  time::Duration,
};
use uuid::Uuid;

use super::{
  Config, cap, classify, fingerprint, invalid, number, path_only, runtime, sha, sql, text,
  validate_config,
  capture::{error_row, strip_prefix},
  storage::{enqueue, execute, query, reload},
};

fn ok(data: Value) -> Response {
  (
    StatusCode::OK,
    Json(json!({"code":200,"msg":"Ok","data":data})),
  )
    .into_response()
}
pub(super) async fn get_config() -> AppResult<Response> {
  let config = reload(runtime()?).await?;
  Ok(ok(serde_json::to_value(config).unwrap()))
}
pub(super) async fn save_config(Json(mut cfg): Json<Config>) -> AppResult<Response> {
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
pub(super) async fn list(q: HashMap<String, String>, errors: bool) -> AppResult<Response> {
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
pub(super) async fn access_list(Query(q): Query<HashMap<String, String>>) -> AppResult<Response> {
  list(q, false).await
}
pub(super) async fn error_list(Query(q): Query<HashMap<String, String>>) -> AppResult<Response> {
  list(q, true).await
}
pub(super) async fn mutation(input: Option<Value>, errors: bool) -> AppResult<Response> {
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
        static FINGERPRINT_RE: LazyLock<Regex> = LazyLock::new(|| Regex::new("^[0-9a-fA-F]{32}$").unwrap());
        if !FINGERPRINT_RE.is_match(&fp) {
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
pub(super) async fn access_delete(Json(input): Json<Value>) -> AppResult<Response> {
  let mut response = mutation(Some(input), false).await?;
  *response.status_mut() = StatusCode::CREATED;
  Ok(response)
}
pub(super) async fn error_delete(Json(input): Json<Value>) -> AppResult<Response> {
  let mut response = mutation(Some(input), true).await?;
  *response.status_mut() = StatusCode::CREATED;
  Ok(response)
}
pub(super) async fn access_clear() -> AppResult<Response> {
  mutation(None, false).await
}
pub(super) async fn error_clear() -> AppResult<Response> {
  mutation(None, true).await
}
pub(super) async fn ingest(State(state): State<AppState>, req: Request) -> AppResult<Response> {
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
