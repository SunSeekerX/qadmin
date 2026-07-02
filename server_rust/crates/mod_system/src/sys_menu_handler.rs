use axum::extract::{Path, Query, State};
use axum::{Extension, Json};
use fred::prelude::*;
use validator::Validate;

use crate::entities::sys_menu;
use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::redis_keys;
use qadmin_core::response::ApiResponse;
use qadmin_core::tree::TreeNode;
use qadmin_infra::app_state::AppState;

use crate::system_dto::{
  CreateMenuBody, MenuListQuery, MenuSelectNode, RoleMenuTreeselectData, UpdateMenuBody,
};
use crate::sys_menu_service::MenuService;

pub async fn list(
  State(state): State<AppState>,
  Query(query): Query<MenuListQuery>,
) -> AppResult<ApiResponse<Vec<sys_menu::Model>>> {
  let result = MenuService::list(&state, &query).await?;
  // 返回扁平列表，前端自行构建树
  Ok(ApiResponse::success(result))
}

pub async fn detail(
  State(state): State<AppState>,
  Path(menu_id): Path<i64>,
) -> AppResult<ApiResponse<sys_menu::Model>> {
  let result = MenuService::detail(&state, menu_id).await?;
  Ok(ApiResponse::success(result))
}

pub async fn add(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<CreateMenuBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let create_by = get_user_name(&state, user.user_id).await;
  MenuService::add(&state, body, &create_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn update(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UpdateMenuBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let update_by = get_user_name(&state, user.user_id).await;
  MenuService::update(&state, body, &update_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn remove(
  State(state): State<AppState>,
  Path(menu_id): Path<i64>,
) -> AppResult<ApiResponse<()>> {
  MenuService::remove(&state, menu_id).await?;
  Ok(ApiResponse::ok())
}

// 菜单下拉树
pub async fn treeselect(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<Vec<TreeNode<MenuSelectNode>>>> {
  let result = MenuService::treeselect(&state).await?;
  Ok(ApiResponse::success(result))
}

// 排除指定菜单及其子菜单的列表
pub async fn exclude_list(
  State(state): State<AppState>,
  Path(menu_id): Path<i64>,
) -> AppResult<ApiResponse<Vec<sys_menu::Model>>> {
  let result = MenuService::exclude_list(&state, menu_id).await?;
  Ok(ApiResponse::success(result))
}

// 角色菜单树 + 已勾选的菜单 ID
pub async fn role_menu_treeselect(
  State(state): State<AppState>,
  Path(role_id): Path<i64>,
) -> AppResult<ApiResponse<RoleMenuTreeselectData>> {
  let result = MenuService::role_menu_treeselect(&state, role_id).await?;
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
