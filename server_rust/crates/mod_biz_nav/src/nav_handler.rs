use axum::extract::{Path, Query, State};
use axum::{Extension, Json};
use fred::prelude::*;
use serde_json::{json, Value};
use validator::Validate;

use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::pagination::PaginationParams;
use qadmin_core::redis_keys;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;

use crate::entities::{biz_nav_category as category, biz_nav_website as website};
use crate::nav_dto::{
  CreateCategoryBody, CreateWebsiteBody, SortBody, UpdateCategoryBody, UpdateWebsiteBody, UrlQuery,
};
use crate::nav_service::{NavDataItem, NavService};
use crate::url_check;

// ========== 前端展示数据（公开） ==========

pub async fn get_nav_data(State(state): State<AppState>) -> AppResult<ApiResponse<Vec<NavDataItem>>> {
  let data = NavService::get_full_nav_data(&state).await?;
  Ok(ApiResponse::success(data))
}

// ========== 分类 ==========

pub async fn get_categories_paging(
  State(state): State<AppState>,
  Query(pagination): Query<PaginationParams>,
) -> AppResult<ApiResponse<PageData<category::Model>>> {
  let (rows, total) =
    NavService::get_categories_paging(&state, pagination.offset(), pagination.limit()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

pub async fn get_category_by_id(
  State(state): State<AppState>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<category::Model>> {
  Ok(ApiResponse::success(NavService::get_category_by_id(&state, id).await?))
}

pub async fn create_category(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<CreateCategoryBody>,
) -> AppResult<ApiResponse<category::Model>> {
  body.validate().map_err(|e| AppError::Validation(e.to_string()))?;
  let operator = get_user_name(&state, user.user_id).await;
  Ok(ApiResponse::created(NavService::create_category(&state, body, &operator).await?))
}

pub async fn update_category(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Path(id): Path<i32>,
  Json(body): Json<UpdateCategoryBody>,
) -> AppResult<ApiResponse<category::Model>> {
  body.validate().map_err(|e| AppError::Validation(e.to_string()))?;
  let operator = get_user_name(&state, user.user_id).await;
  Ok(ApiResponse::success(NavService::update_category(&state, id, body, &operator).await?))
}

pub async fn delete_category(
  State(state): State<AppState>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<Value>> {
  NavService::delete_category(&state, id).await?;
  Ok(ApiResponse::success(json!({ "success": true })))
}

pub async fn bulk_delete_categories(
  State(state): State<AppState>,
  Json(ids): Json<Vec<i32>>,
) -> AppResult<ApiResponse<Value>> {
  NavService::delete_category_by_ids(&state, ids).await?;
  Ok(ApiResponse::success(json!({ "success": true })))
}

// ========== 网站 ==========

pub async fn get_websites(State(state): State<AppState>) -> AppResult<ApiResponse<Vec<website::Model>>> {
  Ok(ApiResponse::success(NavService::get_websites(&state).await?))
}

pub async fn get_website_by_id(
  State(state): State<AppState>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<website::Model>> {
  Ok(ApiResponse::success(NavService::get_website_by_id(&state, id).await?))
}

pub async fn get_websites_by_category(
  State(state): State<AppState>,
  Path(category_id): Path<i32>,
) -> AppResult<ApiResponse<Vec<website::Model>>> {
  Ok(ApiResponse::success(NavService::get_websites_by_category(&state, category_id).await?))
}

pub async fn get_websites_by_category_paging(
  State(state): State<AppState>,
  Path(category_id): Path<i32>,
  Query(pagination): Query<PaginationParams>,
) -> AppResult<ApiResponse<PageData<website::Model>>> {
  let (rows, total) = NavService::get_websites_by_category_paging(
    &state,
    category_id,
    pagination.offset(),
    pagination.limit(),
  )
  .await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

pub async fn create_website(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<CreateWebsiteBody>,
) -> AppResult<ApiResponse<website::Model>> {
  body.validate().map_err(|e| AppError::Validation(e.to_string()))?;
  let operator = get_user_name(&state, user.user_id).await;
  Ok(ApiResponse::created(NavService::create_website(&state, body, &operator).await?))
}

pub async fn update_website(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Path(id): Path<i32>,
  Json(body): Json<UpdateWebsiteBody>,
) -> AppResult<ApiResponse<website::Model>> {
  body.validate().map_err(|e| AppError::Validation(e.to_string()))?;
  let operator = get_user_name(&state, user.user_id).await;
  Ok(ApiResponse::success(NavService::update_website(&state, id, body, &operator).await?))
}

pub async fn delete_website(
  State(state): State<AppState>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<Value>> {
  NavService::delete_website_by_id(&state, id).await?;
  Ok(ApiResponse::success(json!({ "success": true })))
}

pub async fn bulk_delete_websites(
  State(state): State<AppState>,
  Json(ids): Json<Vec<i32>>,
) -> AppResult<ApiResponse<Value>> {
  NavService::delete_website_by_ids(&state, ids).await?;
  Ok(ApiResponse::success(json!({ "success": true })))
}

// ========== 通用 ==========

// 排序：NestJS 用 /:type/:id/sort；这里拆两个独立 handler 对齐同组 URL
pub async fn update_category_sort(
  State(state): State<AppState>,
  Path(id): Path<i32>,
  Json(body): Json<SortBody>,
) -> AppResult<ApiResponse<Value>> {
  NavService::update_sort(&state, "category", id, body.sort).await?;
  Ok(ApiResponse::success(json!({ "success": true })))
}

pub async fn update_website_sort(
  State(state): State<AppState>,
  Path(id): Path<i32>,
  Json(body): Json<SortBody>,
) -> AppResult<ApiResponse<Value>> {
  NavService::update_sort(&state, "website", id, body.sort).await?;
  Ok(ApiResponse::success(json!({ "success": true })))
}

pub async fn update_sort_compat(
  State(state): State<AppState>,
  Path((typ, id)): Path<(String, i32)>,
  Json(body): Json<SortBody>,
) -> AppResult<ApiResponse<Value>> {
  let target = match typ.as_str() {
    "categories" => "category",
    "websites" => "website",
    _ => return Err(AppError::BadRequest("参数错误".into())),
  };
  NavService::update_sort(&state, target, id, body.sort).await?;
  Ok(ApiResponse::success(json!({ "success": true })))
}

pub async fn check_url(Query(q): Query<UrlQuery>) -> AppResult<ApiResponse<Value>> {
  let ok = url_check::check_url(&q.url).await;
  Ok(ApiResponse::success(json!({ "success": ok })))
}

pub async fn get_favicon(Query(q): Query<UrlQuery>) -> AppResult<ApiResponse<String>> {
  Ok(ApiResponse::success(url_check::get_favicon(&q.url)))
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
