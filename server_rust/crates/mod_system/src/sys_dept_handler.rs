use axum::extract::{Path, Query, State};
use axum::{Extension, Json};
use fred::prelude::*;
use validator::Validate;

use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::redis_keys;
use qadmin_core::response::ApiResponse;
use qadmin_core::tree::TreeNode;
use qadmin_infra::app_state::AppState;

use crate::system_dto::{
  CreateDeptBody, DeptListItem, DeptListQuery, DeptSelectNode, RoleDeptTreeselectData,
  UpdateDeptBody,
};
use crate::sys_dept_service::DeptService;

pub async fn list(
  State(state): State<AppState>,
  Query(query): Query<DeptListQuery>,
) -> AppResult<ApiResponse<Vec<DeptListItem>>> {
  let result = DeptService::list(&state, &query).await?;
  Ok(ApiResponse::success(result))
}

pub async fn detail(
  State(state): State<AppState>,
  Path(dept_id): Path<i64>,
) -> AppResult<ApiResponse<DeptListItem>> {
  let result = DeptService::detail(&state, dept_id).await?;
  Ok(ApiResponse::success(result))
}

pub async fn add(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<CreateDeptBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let create_by = get_user_name(&state, user.user_id).await;
  DeptService::add(&state, body, &create_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn update(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UpdateDeptBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let update_by = get_user_name(&state, user.user_id).await;
  DeptService::update(&state, body, &update_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn remove(
  State(state): State<AppState>,
  Path(dept_id): Path<i64>,
) -> AppResult<ApiResponse<()>> {
  DeptService::remove(&state, dept_id).await?;
  Ok(ApiResponse::ok())
}

// 部门下拉树
pub async fn treeselect(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<Vec<TreeNode<DeptSelectNode>>>> {
  let result = DeptService::treeselect(&state).await?;
  Ok(ApiResponse::success(result))
}

// 排除指定部门及其子部门的列表
pub async fn exclude_list(
  State(state): State<AppState>,
  Path(dept_id): Path<i64>,
) -> AppResult<ApiResponse<Vec<DeptListItem>>> {
  let result = DeptService::exclude_list(&state, dept_id).await?;
  Ok(ApiResponse::success(result))
}

// 角色部门树 + 已勾选的部门 ID
pub async fn role_dept_treeselect(
  State(state): State<AppState>,
  Path(role_id): Path<i64>,
) -> AppResult<ApiResponse<RoleDeptTreeselectData>> {
  let result = DeptService::role_dept_treeselect(&state, role_id).await?;
  Ok(ApiResponse::success(result))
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
