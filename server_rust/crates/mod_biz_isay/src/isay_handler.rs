use axum::extract::{Path, Query, State};
use axum::{Extension, Json};
use fred::prelude::*;
use validator::Validate;

use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::pagination::PaginationParams;
use qadmin_core::redis_keys;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;

use crate::isay_dto::{CreateIsayBody, UpdateIsayBody};
use crate::isay_service::{IsayService, PublicItem};
use crate::entities::biz_isay as isay;

#[derive(serde::Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct IsayListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub status: Option<String>,
  pub keyword: Option<String>,
}

pub async fn public_list(
  State(state): State<AppState>,
  Query(q): Query<IsayListQuery>,
) -> AppResult<ApiResponse<PageData<PublicItem>>> {
  let (rows, total) = IsayService::public_list(&state, q.pagination.offset(), q.pagination.limit(), q.keyword.as_deref()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

pub async fn list(
  State(state): State<AppState>,
  Query(q): Query<IsayListQuery>,
) -> AppResult<ApiResponse<PageData<isay::Model>>> {
  let (rows, total) = IsayService::list(&state, q.pagination.offset(), q.pagination.limit(), q.status.as_deref(), q.keyword.as_deref()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

pub async fn get_one(
  State(state): State<AppState>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<isay::Model>> {
  let row = IsayService::find_by_id(&state, id).await?
    .ok_or_else(|| AppError::NotFound(format!("随言ID {} 不存在", id)))?;
  Ok(ApiResponse::success(row))
}

pub async fn add(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<CreateIsayBody>,
) -> AppResult<ApiResponse<isay::Model>> {
  body.validate().map_err(|e| AppError::Validation(e.to_string()))?;
  let operator = get_user_name(&state, user.user_id).await;
  Ok(ApiResponse::created(IsayService::add(&state, body, &operator).await?))
}

pub async fn update(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UpdateIsayBody>,
) -> AppResult<ApiResponse<isay::Model>> {
  body.validate().map_err(|e| AppError::Validation(e.to_string()))?;
  let operator = get_user_name(&state, user.user_id).await;
  Ok(ApiResponse::success(IsayService::update(&state, body, &operator).await?))
}

pub async fn delete(
  State(state): State<AppState>,
  Path(ids): Path<String>,
) -> AppResult<ApiResponse<()>> {
  let id_list: Vec<i32> = ids.split(',').filter_map(|s| s.parse().ok()).collect();
  if id_list.is_empty() {
    return Err(AppError::Validation("参数校验失败".into()));
  }
  IsayService::delete_batch(&state, id_list).await?;
  Ok(ApiResponse::success(()))
}

async fn get_user_name(state: &AppState, user_id: i64) -> String {
  let key = redis_keys::admin_name(user_id);
  let result: Option<String> = state.redis.get(&key).await.unwrap_or(None);
  result.unwrap_or_else(|| "admin".to_string())
}
