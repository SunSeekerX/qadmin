use axum::extract::{Path, State};
use axum::{Extension, Json};
use fred::prelude::*;
use validator::Validate;

use crate::entities::sys_config;
use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::redis_keys;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;

use crate::system_dto::{ConfigListQuery, CreateConfigBody, UpdateConfigBody};
use crate::sys_config_service::ConfigService;

pub async fn list(
  State(state): State<AppState>,
  qadmin_core::extract::QsQuery(query): qadmin_core::extract::QsQuery<ConfigListQuery>,
) -> AppResult<ApiResponse<PageData<sys_config::Model>>> {
  let result = ConfigService::list(&state, &query).await?;
  Ok(ApiResponse::success(result))
}

pub async fn detail(
  State(state): State<AppState>,
  Path(config_id): Path<i64>,
) -> AppResult<ApiResponse<sys_config::Model>> {
  let result = ConfigService::detail(&state, config_id).await?;
  Ok(ApiResponse::success(result))
}

pub async fn by_key(
  State(state): State<AppState>,
  Path(config_key): Path<String>,
) -> AppResult<ApiResponse<String>> {
  let value = ConfigService::by_key(&state, &config_key).await?;
  Ok(ApiResponse::success(value))
}

pub async fn add(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<CreateConfigBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;
  if let Some(ref ct) = body.config_type {
    if !matches!(ct.as_str(), "Y" | "N") {
      return Err(AppError::Validation("configType 只允许 Y/N".to_string()));
    }
  }

  let create_by = get_user_name(&state, user.user_id).await;
  ConfigService::add(&state, body, &create_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn update(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UpdateConfigBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let update_by = get_user_name(&state, user.user_id).await;
  ConfigService::update(&state, body, &update_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn remove(
  State(state): State<AppState>,
  Path(config_ids): Path<String>,
) -> AppResult<ApiResponse<()>> {
  let ids: Vec<i64> = config_ids
    .split(',')
    .filter_map(|s| s.trim().parse().ok())
    .collect();
  ConfigService::remove(&state, ids).await?;
  Ok(ApiResponse::ok())
}

pub async fn refresh_cache(State(state): State<AppState>) -> AppResult<ApiResponse<()>> {
  ConfigService::refresh_cache(&state).await?;
  Ok(ApiResponse::ok())
}

pub async fn export(
  State(state): State<AppState>,
  qadmin_core::extract::QsForm(query): qadmin_core::extract::QsForm<ConfigListQuery>,
) -> Result<impl axum::response::IntoResponse, AppError> {
  let configs = ConfigService::list_all(&state, &query).await?;
  let headers = &["配置ID", "配置名称", "配置键名", "配置键值", "系统内置"];
  let rows: Vec<Vec<String>> = configs
    .iter()
    .map(|c| {
      vec![
        c.config_id.to_string(),
        c.config_name.clone(),
        c.config_key.clone(),
        c.config_value.clone(),
        c.config_type.clone(),
      ]
    })
    .collect();
  let data = qadmin_core::excel::write_csv(headers, &rows);
  Ok(qadmin_core::excel::CsvDownload {
    filename: "configs.csv".to_string(),
    data,
  })
}

async fn get_user_name(state: &AppState, user_id: i64) -> String {
  let key = redis_keys::admin_name(user_id);
  state
    .redis
    .get::<Option<String>, _>(&key)
    .await
    .unwrap_or(None)
    .unwrap_or_else(|| "admin".to_string())
}
