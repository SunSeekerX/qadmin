pub mod entities;
pub mod service;
pub mod storage;

use axum::body::Body;
use axum::extract::{Multipart, Path, Query, State};
use axum::http::header;
use axum::response::{IntoResponse, Response};
use axum::routing::{delete, get, post, put};
use axum::{Extension, Json, Router};
use serde::Deserialize;
use serde_json::{json, Value};

use qadmin_core::auth::{perm, RouteMetadata};
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::pagination::PaginationParams;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;

use entities::{file_config, file_record};
use service::FileService;

fn split_ids(s: &str) -> Vec<i64> {
  s.split(',').filter_map(|x| x.trim().parse().ok()).collect()
}

// 上传文件（multipart 字段名 file）
async fn upload(State(state): State<AppState>, mut multipart: Multipart) -> AppResult<ApiResponse<Value>> {
  let field = multipart
    .next_field()
    .await
    .map_err(|e| AppError::BadRequest(format!("读取上传文件失败: {e}")))?
    .ok_or_else(|| AppError::BadRequest("未接收到上传文件".into()))?;
  let original_name = field.file_name().unwrap_or("unknown").to_string();
  // 扩展名白名单（对齐 NestJS uploadFileFilter，挡 .html/.svg/.js 等）
  qadmin_core::upload::assert_upload_allowed(&original_name)?;
  let mime = field.content_type().unwrap_or("application/octet-stream").to_string();
  let data = field.bytes().await.map_err(|e| AppError::BadRequest(format!("读取文件内容失败: {e}")))?;
  // 单文件 20MB 限制（对齐 NestJS UPLOAD_MAX_FILE_SIZE）
  qadmin_core::upload::assert_upload_size(data.len())?;
  let rec = FileService::upload(&state, &original_name, &data, &mime).await?;
  Ok(ApiResponse::success(json!({ "id": rec.id, "name": rec.name, "url": rec.url, "size": rec.size })))
}

// 下载文件
async fn download(State(state): State<AppState>, Path(id): Path<i64>) -> Result<Response, AppError> {
  let (rec, content) = FileService::get_content(&state, id).await?;
  let ct = if rec.r#type.is_empty() { "application/octet-stream".to_string() } else { rec.r#type.clone() };
  let disposition = format!("attachment; filename=\"{}\"", urlencoding::encode(&rec.name));
  Ok(
    (
      [
        (header::CONTENT_TYPE, ct),
        (header::CONTENT_DISPOSITION, disposition),
      ],
      Body::from(content),
    )
      .into_response(),
  )
}

// ========== 存储配置 ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ConfigListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub name: Option<String>,
}

async fn config_list(State(state): State<AppState>, Query(q): Query<ConfigListQuery>) -> AppResult<ApiResponse<PageData<file_config::Model>>> {
  let (rows, total) = FileService::config_list(&state, q.name.as_deref(), q.pagination.offset(), q.pagination.limit()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ConfigBody {
  pub id: Option<i64>,
  pub name: String,
  pub storage: Option<String>,
  #[serde(default)]
  pub config: Value,
  pub master: Option<String>,
}

const VALID_STORAGES: &[&str] = &["local", "s3", "ftp", "sftp"];

async fn add_config(State(state): State<AppState>, Json(b): Json<ConfigBody>) -> AppResult<ApiResponse<()>> {
  let storage = b.storage.unwrap_or_default();
  if !VALID_STORAGES.contains(&storage.as_str()) {
    return Err(AppError::Validation(format!("storage 必须为 {:?} 之一", VALID_STORAGES)));
  }
  FileService::add_config(&state, b.name, storage, b.config, b.master.unwrap_or_default()).await?;
  Ok(ApiResponse::ok_created())
}

async fn update_config(State(state): State<AppState>, Json(b): Json<ConfigBody>) -> AppResult<ApiResponse<()>> {
  let id = b.id.ok_or_else(|| AppError::BadRequest("id 必填".into()))?;
  let storage = b.storage.unwrap_or_default();
  if !VALID_STORAGES.contains(&storage.as_str()) {
    return Err(AppError::Validation(format!("storage 必须为 {:?} 之一", VALID_STORAGES)));
  }
  FileService::update_config(&state, id, b.name, storage, b.config, b.master.unwrap_or_default()).await?;
  Ok(ApiResponse::ok())
}

async fn set_master(State(state): State<AppState>, Path(id): Path<i64>) -> AppResult<ApiResponse<()>> {
  FileService::set_master(&state, id).await?;
  Ok(ApiResponse::ok())
}

async fn delete_config(State(state): State<AppState>, Path(ids): Path<String>) -> AppResult<ApiResponse<()>> {
  FileService::delete_config(&state, split_ids(&ids)).await?;
  Ok(ApiResponse::ok())
}

// ========== 文件 ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct FileListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub name: Option<String>,
}

async fn list(State(state): State<AppState>, Query(q): Query<FileListQuery>) -> AppResult<ApiResponse<PageData<file_record::Model>>> {
  let (rows, total) = FileService::file_list(&state, q.name.as_deref(), q.pagination.offset(), q.pagination.limit()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

async fn remove(State(state): State<AppState>, Path(ids): Path<String>) -> AppResult<ApiResponse<()>> {
  FileService::delete_file(&state, split_ids(&ids)).await?;
  Ok(ApiResponse::ok())
}

// 路由，对齐 NestJS FileController（/infra/file）；config/* 在 {ids} 兜底前声明
pub fn routes(state: AppState) -> Router {
  let meta = |p: &str| Extension(RouteMetadata { required_perms: Some(perm(p)), ..Default::default() });
  Router::new()
    .merge(Router::new().route("/infra/file/upload", post(upload)).route_layer(meta("infra:file:add")))
    .merge(Router::new().route("/infra/file/download/{id}", get(download)).route_layer(meta("infra:file:query")))
    .merge(Router::new().route("/infra/file/config/list", get(config_list)).route_layer(meta("infra:file-config:query")))
    .merge(Router::new().route("/infra/file/config", post(add_config)).route_layer(meta("infra:file-config:add")))
    .merge(Router::new().route("/infra/file/config", put(update_config)).route_layer(meta("infra:file-config:edit")))
    .merge(Router::new().route("/infra/file/config/{id}/master", put(set_master)).route_layer(meta("infra:file-config:edit")))
    .merge(Router::new().route("/infra/file/config/{ids}", delete(delete_config)).route_layer(meta("infra:file-config:remove")))
    .merge(Router::new().route("/infra/file/list", get(list)).route_layer(meta("infra:file:query")))
    .merge(Router::new().route("/infra/file/{ids}", delete(remove)).route_layer(meta("infra:file:remove")))
    .with_state(state)
}
