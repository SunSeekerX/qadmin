use axum::extract::{Path, Query, State};
use axum::Json;
use serde::Deserialize;
use serde_json::{json, Value};

use qadmin_core::error::AppResult;
use qadmin_core::pagination::PaginationParams;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;

use crate::entities::{gen_table, gen_table_column};
use crate::gen_service::{DbTableRow, GenService};

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct GenListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub table_name: Option<String>,
  pub table_comment: Option<String>,
}

pub async fn list(
  State(state): State<AppState>,
  Query(q): Query<GenListQuery>,
) -> AppResult<ApiResponse<PageData<gen_table::Model>>> {
  let (rows, total) = GenService::list(
    &state,
    q.table_name.as_deref(),
    q.table_comment.as_deref(),
    q.pagination.offset(),
    q.pagination.limit(),
  )
  .await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

pub async fn db_list(
  State(state): State<AppState>,
  Query(q): Query<GenListQuery>,
) -> AppResult<ApiResponse<PageData<DbTableRow>>> {
  let (rows, total) = GenService::list_db_tables(
    &state,
    q.table_name.as_deref(),
    q.table_comment.as_deref(),
    q.pagination.offset(),
    q.pagination.limit(),
  )
  .await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

pub async fn preview(
  State(state): State<AppState>,
  Path(table_id): Path<i64>,
) -> AppResult<ApiResponse<std::collections::HashMap<String, String>>> {
  Ok(ApiResponse::success(GenService::preview(&state, table_id).await?))
}

pub async fn gen_code(
  State(state): State<AppState>,
  Path(table_name): Path<String>,
) -> AppResult<ApiResponse<Value>> {
  let dir = GenService::gen_code(&state, &table_name).await?;
  Ok(ApiResponse::success(json!({ "path": dir })))
}

pub async fn synch_db(
  State(state): State<AppState>,
  Path(table_name): Path<String>,
) -> AppResult<ApiResponse<()>> {
  GenService::synch_db(&state, &table_name).await?;
  Ok(ApiResponse::ok())
}

// 表 + 字段详情（res.data = { info, rows, tables }）
pub async fn get_info(State(state): State<AppState>, Path(table_id): Path<i64>) -> AppResult<ApiResponse<Value>> {
  let (table, cols) = GenService::get_info(&state, table_id).await?;
  Ok(ApiResponse::success(json!({
    "info": table,
    "rows": cols,
    "tables": [],
  })))
}

#[derive(Debug, Deserialize)]
pub struct ImportQuery {
  pub tables: Option<String>,
}

pub async fn import_table(
  State(state): State<AppState>,
  Query(q): Query<ImportQuery>,
) -> AppResult<ApiResponse<()>> {
  let names: Vec<String> = q
    .tables
    .unwrap_or_default()
    .split(',')
    .filter(|s| !s.trim().is_empty())
    .map(|s| s.trim().to_string())
    .collect();
  GenService::import_tables(&state, names).await?;
  Ok(ApiResponse::ok())
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct UpdateGenBody {
  #[serde(flatten)]
  pub table: gen_table::Model,
  #[serde(default)]
  pub columns: Vec<gen_table_column::Model>,
}

pub async fn update(
  State(state): State<AppState>,
  Json(body): Json<UpdateGenBody>,
) -> AppResult<ApiResponse<()>> {
  GenService::update(&state, body.table, body.columns).await?;
  Ok(ApiResponse::ok())
}

pub async fn remove(State(state): State<AppState>, Path(table_ids): Path<String>) -> AppResult<ApiResponse<()>> {
  let ids: Vec<i64> = table_ids.split(',').filter_map(|s| s.trim().parse().ok()).collect();
  GenService::delete(&state, ids).await?;
  Ok(ApiResponse::ok())
}
