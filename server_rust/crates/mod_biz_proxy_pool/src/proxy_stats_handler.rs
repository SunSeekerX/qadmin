// 代理池统计 Handler（ClickHouse 查询）

use axum::extract::{Path, Query, State};
use clickhouse::Client;
use serde::Deserialize;
use serde_json::json;
use tokio::io::AsyncBufReadExt;

use qadmin_core::error::{AppError, AppResult};
use qadmin_core::response::ApiResponse;
use qadmin_infra::app_state::AppState;
use qadmin_mod_base_tenant::tenant_context;

const TENANT_FILTER: &str = "({tenantEnable:UInt8} = 0 OR tenant_id = {tenantId:UInt32})";

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct DashboardStatsQuery {
  pub time_range: Option<String>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct SwitchLogsQuery {
  pub page_num: Option<u64>,
  pub page_size: Option<u64>,
  pub proxy_id: Option<i32>,
  pub switch_source: Option<String>,
  pub context_key: Option<String>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct LatencyTrendQuery {
  pub time_range: Option<String>,
  pub context_key: Option<String>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ContextHistoryQuery {
  pub time_range: Option<String>,
}

fn build_client(state: &AppState) -> Option<Client> {
  let config = state.config.clickhouse.as_ref()?;
  Some(Client::default()
    .with_url(&config.url)
    .with_user(&config.user)
    .with_password(&config.password)
    .with_database(&config.database))
}

async fn query_json(client: &Client, sql: &str, params: &[(&str, serde_json::Value)]) -> AppResult<Vec<serde_json::Value>> {
  let enabled = tenant_context::is_enabled() && !tenant_context::is_ignore();
  let tenant_id = if enabled {
    tenant_context::get_tenant_id().ok_or_else(|| AppError::Forbidden("租户上下文不存在".into()))?
  } else { 0 };
  let mut query = client.query(sql).param("tenantEnable", u8::from(enabled)).param("tenantId", tenant_id);
  for (name, value) in params { query = query.param(name, value); }
  // CH 查询/读取失败统一 503（对齐 NestJS clickhouse.service：任何失败抛 ClickHouseUnavailable，不伪装成空/500）
  // 错误细节仅服务端日志记录，对外返回通用文案，避免向已登录调用方泄露驱动/连通性信息（对齐 NestJS/Go）
  let fetch = async {
    let cursor = query.fetch_bytes("JSONEachRow")
      .map_err(|e| { tracing::warn!("ClickHouse 查询失败: {e}"); AppError::ServiceUnavailable("ClickHouse 统计服务不可用".into()) })?;
    let mut lines = cursor.lines();
    let mut rows = Vec::new();
    while let Some(line) = lines.next_line().await
      .map_err(|e| { tracing::warn!("ClickHouse 读取失败: {e}"); AppError::ServiceUnavailable("ClickHouse 统计服务不可用".into()) })? {
      if line.trim().is_empty() { continue; }
      let value = serde_json::from_str::<serde_json::Value>(&line)
        .map_err(|e| { tracing::warn!("ClickHouse 返回格式无效: {e}"); AppError::ServiceUnavailable("ClickHouse 统计服务不可用".into()) })?;
      rows.push(value);
    }
    Ok::<Vec<serde_json::Value>, AppError>(rows)
  };
  // 请求级 8s 硬超时：CH 卡住时快速失败返 503，不让请求长期挂住（对齐 NestJS 8s 读超时 / Go 10s ctx）
  match tokio::time::timeout(std::time::Duration::from_secs(8), fetch).await {
    Ok(result) => result,
    Err(_) => {
      tracing::warn!("ClickHouse 查询超时(8s): {sql}");
      Err(AppError::ServiceUnavailable("ClickHouse 统计服务不可用".into()))
    }
  }
}

fn resolve_time_range(time_range: &str) -> &str {
  match time_range {
    "1h" => "1 HOUR",
    "6h" => "6 HOUR",
    "24h" => "24 HOUR",
    "7d" => "7 DAY",
    "30d" => "30 DAY",
    _ => "1 HOUR",
  }
}

fn resolve_time_bucket(time_range: &str) -> &str {
  match time_range {
    "7d" | "30d" => "toStartOfHour(event_time)",
    "24h" => "toStartOfFiveMinutes(event_time)",
    _ => "toStartOfMinute(event_time)",
  }
}

// GET /proxy/stats/dashboard
pub async fn dashboard(
  State(state): State<AppState>,
  Query(query): Query<DashboardStatsQuery>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let client = match build_client(&state) {
    Some(c) => c,
    None => return Ok(ApiResponse::success(json!({
      "summary": {"total": "0", "success": "0", "avg_latency": "0"},
      "latencyTrend": [],
      "trafficDist": [],
      "errorStats": { "byProxy": [], "byContext": [] },
    }))),
  };
  let time_range = query.time_range.as_deref().unwrap_or("1h");
  let interval = resolve_time_range(time_range);
  let bucket = resolve_time_bucket(time_range);

  let summary_sql = format!(
    "SELECT count() AS total, countIf(success = 1) AS success, avg(latency_ms) AS avg_latency FROM biz_proxy_request_log WHERE {TENANT_FILTER} AND event_time >= now() - INTERVAL {interval}"
  );
  let latency_sql = format!(
    "SELECT {bucket} AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE {TENANT_FILTER} AND event_time >= now() - INTERVAL {interval} GROUP BY minute ORDER BY minute"
  );
  let traffic_sql = format!(
    "SELECT proxy_id, count() AS requests FROM biz_proxy_request_log WHERE {TENANT_FILTER} AND event_time >= now() - INTERVAL {interval} GROUP BY proxy_id ORDER BY requests DESC"
  );
  let error_by_proxy_sql = format!(
    "SELECT proxy_id, error_type, count() AS cnt FROM biz_proxy_request_log WHERE {TENANT_FILTER} AND event_time >= now() - INTERVAL {interval} AND success = 0 GROUP BY proxy_id, error_type ORDER BY proxy_id"
  );
  let error_by_ctx_sql = format!(
    "SELECT context_key, error_type, count() AS cnt FROM biz_proxy_request_log WHERE {TENANT_FILTER} AND event_time >= now() - INTERVAL {interval} AND success = 0 GROUP BY context_key, error_type ORDER BY context_key"
  );

  let (summary, latency_trend, traffic_dist, error_by_proxy, error_by_ctx) = tokio::try_join!(
    query_json(&client, &summary_sql, &[]),
    query_json(&client, &latency_sql, &[]),
    query_json(&client, &traffic_sql, &[]),
    query_json(&client, &error_by_proxy_sql, &[]),
    query_json(&client, &error_by_ctx_sql, &[]),
  )?;

  Ok(ApiResponse::success(json!({
    "summary": summary.first().unwrap_or(&json!({"total": "0", "success": "0", "avg_latency": "0"})),
    "latencyTrend": latency_trend,
    "trafficDist": traffic_dist,
    "errorStats": { "byProxy": error_by_proxy, "byContext": error_by_ctx },
  })))
}

// GET /proxy/stats/switch-logs
pub async fn switch_logs(
  State(state): State<AppState>,
  Query(query): Query<SwitchLogsQuery>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let client = match build_client(&state) {
    Some(c) => c,
    None => return Ok(ApiResponse::success(json!({ "rows": [], "total": 0 }))),
  };
  let page_num = query.page_num.unwrap_or(1).max(1);
  let page_size = query.page_size.unwrap_or(20).min(100);
  let offset = (page_num - 1) * page_size;

  let mut conditions = vec![TENANT_FILTER.to_string()];
  let mut params = vec![];
  if let Some(proxy_id) = query.proxy_id {
    conditions.push(format!("(proxy_id_from = {proxy_id} OR proxy_id_to = {proxy_id})"));
  }
  if let Some(ref source) = query.switch_source {
    conditions.push("switch_source = {switchSource:String}".to_string());
    params.push(("switchSource", json!(source)));
  }
  if let Some(ref ctx) = query.context_key {
    conditions.push("context_key = {contextKey:String}".to_string());
    params.push(("contextKey", json!(ctx)));
  }
  let where_clause = conditions.join(" AND ");

  let count_sql = format!("SELECT count() AS cnt FROM biz_proxy_switch_log WHERE {where_clause}");
  let rows_sql = format!(
    "SELECT event_time, proxy_id_from, proxy_id_to, context_key, switch_source, channel_id, channel_key_id, reason, detail FROM biz_proxy_switch_log WHERE {where_clause} ORDER BY event_time DESC LIMIT {page_size} OFFSET {offset}"
  );

  let (count_rows, rows) = tokio::try_join!(
    query_json(&client, &count_sql, &params),
    query_json(&client, &rows_sql, &params),
  )?;

  let total: u64 = count_rows.first()
    .and_then(|r| r.get("cnt"))
    .and_then(|v| {
      v.as_u64()
        .or_else(|| v.as_i64().and_then(|n| if n >= 0 { Some(n as u64) } else { None }))
        .or_else(|| v.as_str().and_then(|s| s.parse().ok()))
    })
    .unwrap_or(0);

  Ok(ApiResponse::success(json!({ "rows": rows, "total": total })))
}

// GET /proxy/:id/latency-trend
pub async fn latency_trend(
  State(state): State<AppState>,
  Path(proxy_id): Path<i32>,
  Query(query): Query<LatencyTrendQuery>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let client = match build_client(&state) {
    Some(c) => c,
    None => return Ok(ApiResponse::success(json!([]))),
  };
  let time_range = query.time_range.as_deref().unwrap_or("1h");
  let interval = resolve_time_range(time_range);
  let bucket = resolve_time_bucket(time_range);

  let ctx_filter = query.context_key.as_ref()
    .map(|_| "AND context_key = {contextKey:String}".to_string())
    .unwrap_or_default();

  let sql = format!(
    "SELECT {bucket} AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE {TENANT_FILTER} AND proxy_id = {proxy_id} AND event_time >= now() - INTERVAL {interval} {ctx_filter} GROUP BY minute ORDER BY minute"
  );

  let params: Vec<_> = query.context_key.as_ref().map(|value| vec![("contextKey", json!(value))]).unwrap_or_default();
  let rows = query_json(&client, &sql, &params).await?;
  Ok(ApiResponse::success(json!(rows)))
}

// GET /proxy/:id/context-history
pub async fn context_history(
  State(state): State<AppState>,
  Path(proxy_id): Path<i32>,
  Query(query): Query<ContextHistoryQuery>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let client = match build_client(&state) {
    Some(c) => c,
    None => return Ok(ApiResponse::success(json!([]))),
  };
  let time_range = query.time_range.as_deref().unwrap_or("1h");
  let interval = resolve_time_range(time_range);

  let sql = format!(
    "SELECT context_key, count() AS requests, countIf(success = 1) / count() AS success_rate, avg(latency_ms) AS avg_latency, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE {TENANT_FILTER} AND proxy_id = {proxy_id} AND event_time >= now() - INTERVAL {interval} GROUP BY context_key"
  );

  let rows = query_json(&client, &sql, &[]).await?;
  Ok(ApiResponse::success(json!(rows)))
}
