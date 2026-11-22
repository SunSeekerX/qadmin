use axum::extract::{Path, Query, State};
use axum::{Extension, Json};
use serde_json::Value;
use validator::Validate;

use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::redis_keys;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;
use fred::prelude::*;

use crate::entities::{sys_tenant, sys_tenant_package};
use crate::package_service::PackageService;
use crate::tenant_dto::{
  CreatePackageBody, CreateTenantBody, NameQuery, PackageListQuery, RegisterTenantBody,
  TenantListQuery, UpdatePackageBody, UpdateTenantBody, WebsiteQuery,
};
use crate::tenant_service::TenantService;

// ========== 公开接口 ==========

pub async fn simple_list(State(state): State<AppState>) -> AppResult<ApiResponse<Vec<Value>>> {
  Ok(ApiResponse::success(TenantService::get_simple_list(&state).await?))
}

// 租户自助注册（公开），对齐 NestJS register
pub async fn register(
  State(state): State<AppState>,
  Json(body): Json<RegisterTenantBody>,
) -> AppResult<ApiResponse<i32>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;
  let tenant_id = TenantService::register_tenant(&state, body).await?;
  Ok(ApiResponse::success(tenant_id))
}

pub async fn get_id_by_website(
  State(state): State<AppState>,
  Query(q): Query<WebsiteQuery>,
) -> AppResult<ApiResponse<Option<i32>>> {
  let id = TenantService::get_tenant_id_by_website(&state, q.website.as_deref().unwrap_or("")).await?;
  Ok(ApiResponse::success(id))
}

pub async fn get_id_by_name(
  State(state): State<AppState>,
  Query(q): Query<NameQuery>,
) -> AppResult<ApiResponse<Option<i32>>> {
  let id = TenantService::get_tenant_id_by_name(&state, q.name.as_deref().unwrap_or("")).await?;
  Ok(ApiResponse::success(id))
}

// ========== 平台超管：租户 ==========

pub async fn list(
  State(state): State<AppState>,
  Query(q): Query<TenantListQuery>,
) -> AppResult<ApiResponse<PageData<sys_tenant::Model>>> {
  let (rows, total) = TenantService::list(
    &state,
    q.name.as_deref(),
    q.status.as_deref(),
    q.pagination.offset(),
    q.pagination.limit(),
  )
  .await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

pub async fn get(
  State(state): State<AppState>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<Option<sys_tenant::Model>>> {
  Ok(ApiResponse::success(TenantService::find_by_id(&state, id).await?))
}

pub async fn add(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<CreateTenantBody>,
) -> AppResult<ApiResponse<()>> {
  body.validate().map_err(|e| AppError::Validation(e.to_string()))?;
  let create_by = get_user_name(&state, user.user_id).await;
  TenantService::create_tenant(&state, body, &create_by).await?;
  Ok(ApiResponse::ok_created())
}

pub async fn update(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UpdateTenantBody>,
) -> AppResult<ApiResponse<()>> {
  body.validate().map_err(|e| AppError::Validation(e.to_string()))?;
  let update_by = get_user_name(&state, user.user_id).await;
  TenantService::update_tenant(&state, body, &update_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn remove(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Path(ids): Path<String>,
) -> AppResult<ApiResponse<()>> {
  let tenant_ids: Vec<i32> = ids.split(',').filter_map(|s| s.trim().parse().ok()).collect();
  let update_by = get_user_name(&state, user.user_id).await;
  TenantService::delete_tenant(&state, tenant_ids, &update_by).await?;
  Ok(ApiResponse::ok())
}

// ========== 平台超管：套餐 ==========

pub async fn package_enabled_list(State(state): State<AppState>) -> AppResult<ApiResponse<Vec<Value>>> {
  Ok(ApiResponse::success(PackageService::list_enabled(&state).await?))
}

pub async fn package_list(
  State(state): State<AppState>,
  Query(q): Query<PackageListQuery>,
) -> AppResult<ApiResponse<PageData<sys_tenant_package::Model>>> {
  let (rows, total) = PackageService::list(
    &state,
    q.name.as_deref(),
    q.status.as_deref(),
    q.pagination.offset(),
    q.pagination.limit(),
  )
  .await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

pub async fn package_get(
  State(state): State<AppState>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<Option<sys_tenant_package::Model>>> {
  Ok(ApiResponse::success(PackageService::find_by_id(&state, id).await?))
}

pub async fn package_add(
  State(state): State<AppState>,
  Json(body): Json<CreatePackageBody>,
) -> AppResult<ApiResponse<()>> {
  body.validate().map_err(|e| AppError::Validation(e.to_string()))?;
  PackageService::add(&state, body).await?;
  Ok(ApiResponse::ok_created())
}

pub async fn package_update(
  State(state): State<AppState>,
  Json(body): Json<UpdatePackageBody>,
) -> AppResult<ApiResponse<()>> {
  body.validate().map_err(|e| AppError::Validation(e.to_string()))?;
  let menu_changed = PackageService::update(&state, body.package_id, body.name, body.status, body.menu_ids.clone()).await?;
  if menu_changed {
    TenantService::on_package_menu_change(&state, body.package_id, &body.menu_ids).await?;
  }
  Ok(ApiResponse::ok())
}

pub async fn package_remove(
  State(state): State<AppState>,
  Path(ids): Path<String>,
) -> AppResult<ApiResponse<()>> {
  let package_ids: Vec<i32> = ids.split(',').filter_map(|s| s.trim().parse().ok()).collect();
  let state2 = state.clone();
  PackageService::delete(&state, package_ids, move |pid| {
    let st = state2.clone();
    Box::pin(async move { TenantService::count_by_package_id(&st, pid).await })
  })
  .await?;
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
