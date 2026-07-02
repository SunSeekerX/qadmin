use axum::extract::{Query, State};
use serde::Deserialize;

use qadmin_core::error::{AppError, AppResult};
use qadmin_core::response::ApiResponse;
use qadmin_infra::app_state::AppState;

use crate::mon_resource_service::{
  RedisMemorySummary, ResourceMonitorService, TableSizeSnapshot,
};

// ========== 查询参数 ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TableSizeTrendQuery {
  pub table_name: String,
  pub days: Option<i32>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct RedisMemoryHistoryQuery {
  pub limit: Option<i32>,
}

// ========== 处理函数 ==========

pub async fn table_sizes(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<Vec<TableSizeSnapshot>>> {
  let data = ResourceMonitorService::get_latest_table_sizes(&state).await?;
  Ok(ApiResponse::success(data))
}

pub async fn table_sizes_trend(
  State(state): State<AppState>,
  Query(query): Query<TableSizeTrendQuery>,
) -> AppResult<ApiResponse<Vec<TableSizeSnapshot>>> {
  if let Some(days) = query.days {
    if days < 1 {
      return Err(AppError::Validation("days 最小值为1".to_string()));
    }
  }
  let days = query.days.unwrap_or(7);
  let data =
    ResourceMonitorService::get_table_size_trend(&state, &query.table_name, days).await?;
  Ok(ApiResponse::success(data))
}

pub async fn redis_memory(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let data = ResourceMonitorService::get_latest_redis_memory(&state.redis).await?;
  Ok(ApiResponse::success(data.unwrap_or(serde_json::Value::Null)))
}

pub async fn redis_memory_history(
  State(state): State<AppState>,
  Query(query): Query<RedisMemoryHistoryQuery>,
) -> AppResult<ApiResponse<Vec<RedisMemorySummary>>> {
  let limit = query.limit.unwrap_or(24);
  let data = ResourceMonitorService::get_redis_memory_history(&state.redis, limit).await?;
  Ok(ApiResponse::success(data))
}
