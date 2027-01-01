use sea_orm::{ConnectionTrait, DbBackend, Statement};
use serde_json::{Value, json};
use std::{
  sync::atomic::Ordering,
  time::Duration,
};

use qadmin_core::error::{AppError, AppResult};

use super::{Config, RUNTIME, Runtime, classify, fingerprint, invalid, number, text, validate_config};

pub(super) fn enqueue(table: &str, mut row: Value) {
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
pub(super) async fn execute(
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
pub(super) async fn query(r: &Runtime, sql: &str, params: &[(String, String)]) -> AppResult<Vec<Value>> {
  execute(r, &format!("{sql} FORMAT JSONEachRow"), params, None)
    .await?
    .lines()
    .filter(|s| !s.is_empty())
    .map(|s| serde_json::from_str(s).map_err(|e| AppError::Internal(e.to_string())))
    .collect()
}
pub(super) async fn flush(r: &Runtime) {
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

pub(super) async fn reload(r: &Runtime) -> AppResult<Config> {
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
