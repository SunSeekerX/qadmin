use axum::extract::{Path, Query, State};

use qadmin_core::error::AppResult;
use qadmin_core::response::ApiResponse;
use qadmin_infra::app_state::AppState;

use crate::monitor_dto::TableDataQuery;
use crate::mon_database_service::DatabaseService;

pub async fn schema_diff(State(state): State<AppState>) -> AppResult<ApiResponse<serde_json::Value>> {
  let result = crate::mysql_schema_diff::schema_diff(&state).await?;
  Ok(ApiResponse::success(result))
}

// GET /monitor/database/tables
pub async fn tables(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<Vec<serde_json::Value>>> {
  let result = DatabaseService::get_tables(&state).await?;
  Ok(ApiResponse::success(result))
}

// GET /monitor/database/size
pub async fn database_size(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let result = DatabaseService::get_database_size(&state).await?;
  Ok(ApiResponse::success(result))
}

// GET /monitor/database/columns/:tableName
pub async fn columns(
  State(state): State<AppState>,
  Path(table_name): Path<String>,
) -> AppResult<ApiResponse<Vec<serde_json::Value>>> {
  let result = DatabaseService::get_columns(&state, &table_name).await?;
  Ok(ApiResponse::success(result))
}

// GET /monitor/database/indexes/:tableName
pub async fn indexes(
  State(state): State<AppState>,
  Path(table_name): Path<String>,
) -> AppResult<ApiResponse<Vec<serde_json::Value>>> {
  let result = DatabaseService::get_indexes(&state, &table_name).await?;
  Ok(ApiResponse::success(result))
}

// GET /monitor/database/data/:tableName
pub async fn data(
  State(state): State<AppState>,
  Path(table_name): Path<String>,
  Query(query): Query<TableDataQuery>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let result = DatabaseService::get_table_data(&state, &table_name, &query).await?;
  Ok(ApiResponse::success(result))
}

// GET /monitor/database/create-sql/:tableName
pub async fn create_sql(
  State(state): State<AppState>,
  Path(table_name): Path<String>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let result = DatabaseService::get_create_sql(&state, &table_name).await?;
  Ok(ApiResponse::success(result))
}
