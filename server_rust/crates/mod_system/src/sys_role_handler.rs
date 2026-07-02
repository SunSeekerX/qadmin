use axum::extract::{Path, Query, State};
use axum::response::Response;
use axum::{Extension, Json};
use fred::prelude::*;
use validator::Validate;

use crate::entities::sys_role;
use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::redis_keys;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;

use crate::system_dto::{
  AllocatedListQuery, AllocatedUserItem, CancelAllAuthUserQuery, CancelAuthUserBody,
  RoleChangeStatusBody, CreateRoleBody, DataScopeBody, RoleListQuery, UpdateRoleBody,
};
use crate::sys_role_service::RoleService;

pub async fn list(
  State(state): State<AppState>,
  qadmin_core::extract::QsQuery(query): qadmin_core::extract::QsQuery<RoleListQuery>,
) -> AppResult<ApiResponse<PageData<sys_role::Model>>> {
  let result = RoleService::list(&state, &query).await?;
  Ok(ApiResponse::success(result))
}

pub async fn detail(
  State(state): State<AppState>,
  Path(role_id): Path<i64>,
) -> AppResult<ApiResponse<sys_role::Model>> {
  let result = RoleService::detail(&state, role_id).await?;
  Ok(ApiResponse::success(result))
}

pub async fn add(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<CreateRoleBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let create_by = get_user_name(&state, user.user_id).await;
  RoleService::add(&state, body, &create_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn update(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UpdateRoleBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let update_by = get_user_name(&state, user.user_id).await;
  RoleService::update(&state, body, &update_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn remove(
  State(state): State<AppState>,
  Path(role_ids): Path<String>,
) -> AppResult<ApiResponse<()>> {
  let ids: Vec<i64> = role_ids
    .split(',')
    .filter_map(|s| s.trim().parse().ok())
    .collect();
  RoleService::remove(&state, ids).await?;
  Ok(ApiResponse::ok())
}

// 分配数据权限
pub async fn data_scope(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<DataScopeBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let update_by = get_user_name(&state, user.user_id).await;
  RoleService::update_data_scope(&state, body, &update_by).await?;
  Ok(ApiResponse::ok())
}

// 更改角色状态
pub async fn change_status(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<RoleChangeStatusBody>,
) -> AppResult<ApiResponse<()>> {
  let update_by = get_user_name(&state, user.user_id).await;
  RoleService::change_status(&state, body, &update_by).await?;
  Ok(ApiResponse::ok())
}

// 导出角色列表（CSV）
pub async fn export(
  State(state): State<AppState>,
  qadmin_core::extract::QsForm(query): qadmin_core::extract::QsForm<RoleListQuery>,
) -> AppResult<Response> {
  let roles = RoleService::list_all(&state, &query).await?;
  let mut csv = String::from("角色编号,角色名称,权限字符,显示顺序,数据范围,状态,创建时间\n");
  for role in &roles {
    let data_scope = match role.data_scope.as_str() {
      "1" => "全部数据权限",
      "2" => "自定数据权限",
      "3" => "本部门数据权限",
      "4" => "本部门及以下数据权限",
      "5" => "仅本人数据权限",
      _ => "未知",
    };
    let status = if role.status == "0" { "正常" } else { "停用" };
    csv.push_str(&format!(
      "{},{},{},{},{},{},{}\n",
      role.role_id, role.role_name, role.role_key, role.role_sort,
      data_scope, status, role.create_time.format("%Y-%m-%d %H:%M:%S"),
    ));
  }
  let bytes = csv.into_bytes();
  Ok(Response::builder()
    .header("Content-Type", "text/csv; charset=utf-8")
    .header("Content-Disposition", "attachment; filename=roles.csv")
    .body(axum::body::Body::from(bytes))
    .unwrap())
}

// 查询角色下已分配的用户列表
pub async fn allocated_list(
  State(state): State<AppState>,
  Query(query): Query<AllocatedListQuery>,
) -> AppResult<ApiResponse<PageData<AllocatedUserItem>>> {
  let result = RoleService::allocated_list(&state, &query).await?;
  Ok(ApiResponse::success(result))
}

// 查询角色下未分配的用户列表
pub async fn unallocated_list(
  State(state): State<AppState>,
  Query(query): Query<AllocatedListQuery>,
) -> AppResult<ApiResponse<PageData<AllocatedUserItem>>> {
  let result = RoleService::unallocated_list(&state, &query).await?;
  Ok(ApiResponse::success(result))
}

// 单个取消用户角色授权
pub async fn cancel_auth_user(
  State(state): State<AppState>,
  Json(body): Json<CancelAuthUserBody>,
) -> AppResult<ApiResponse<()>> {
  RoleService::cancel_auth_users(&state, body.role_id, vec![body.user_id]).await?;
  Ok(ApiResponse::ok())
}

// 批量取消用户角色授权
pub async fn cancel_all_auth_user(
  State(state): State<AppState>,
  Query(query): Query<CancelAllAuthUserQuery>,
) -> AppResult<ApiResponse<()>> {
  let user_ids: Vec<i64> = query
    .user_ids
    .split(',')
    .filter_map(|s| s.trim().parse().ok())
    .collect();
  RoleService::cancel_auth_users(&state, query.role_id, user_ids).await?;
  Ok(ApiResponse::ok())
}

// 给角色批量分配用户
pub async fn select_all_auth_user(
  State(state): State<AppState>,
  Query(query): Query<CancelAllAuthUserQuery>,
) -> AppResult<ApiResponse<()>> {
  let user_ids: Vec<i64> = query
    .user_ids
    .split(',')
    .filter_map(|s| s.trim().parse().ok())
    .collect();
  RoleService::select_all_auth_users(&state, query.role_id, user_ids).await?;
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
