use axum::extract::{Path, Query, State};
use axum::{Extension, Json};
use fred::prelude::*;
use validator::Validate;

use crate::entities::sys_notice;
use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::redis_keys;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;

use crate::system_dto::{CreateNoticeBody, NoticeListQuery, UpdateNoticeBody};
use crate::sys_notice_service::NoticeService;

pub async fn list(
  State(state): State<AppState>,
  Query(query): Query<NoticeListQuery>,
) -> AppResult<ApiResponse<PageData<sys_notice::Model>>> {
  let result = NoticeService::list(&state, &query).await?;
  Ok(ApiResponse::success(result))
}

pub async fn detail(
  State(state): State<AppState>,
  Path(notice_id): Path<i64>,
) -> AppResult<ApiResponse<sys_notice::Model>> {
  let result = NoticeService::detail(&state, notice_id).await?;
  Ok(ApiResponse::success(result))
}

pub async fn add(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<CreateNoticeBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let create_by = get_user_name(&state, user.user_id).await;
  NoticeService::add(&state, body, &create_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn update(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UpdateNoticeBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let update_by = get_user_name(&state, user.user_id).await;
  NoticeService::update(&state, body, &update_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn remove(
  State(state): State<AppState>,
  Path(notice_ids): Path<String>,
) -> AppResult<ApiResponse<()>> {
  let ids: Vec<i64> = notice_ids
    .split(',')
    .filter_map(|s| s.trim().parse().ok())
    .collect();
  NoticeService::remove(&state, ids).await?;
  Ok(ApiResponse::ok())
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
