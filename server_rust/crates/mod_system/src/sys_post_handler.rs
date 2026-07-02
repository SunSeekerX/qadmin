use axum::extract::{Path, Query, State};
use axum::{Extension, Json};
use fred::prelude::*;
use validator::Validate;

use crate::entities::sys_post;
use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::redis_keys;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;

use crate::system_dto::{CreatePostBody, PostListQuery, UpdatePostBody};
use crate::sys_post_service::PostService;

pub async fn list(
  State(state): State<AppState>,
  Query(query): Query<PostListQuery>,
) -> AppResult<ApiResponse<PageData<sys_post::Model>>> {
  let result = PostService::list(&state, &query).await?;
  Ok(ApiResponse::success(result))
}

pub async fn detail(
  State(state): State<AppState>,
  Path(post_id): Path<i64>,
) -> AppResult<ApiResponse<sys_post::Model>> {
  let result = PostService::detail(&state, post_id).await?;
  Ok(ApiResponse::success(result))
}

pub async fn add(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<CreatePostBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  // XSS 防御：拒绝含 <script 标签的输入
  if body.post_name.to_lowercase().contains("<script") {
    return Err(AppError::Validation("字段包含非法字符".to_string()));
  }

  let create_by = get_user_name(&state, user.user_id).await;
  PostService::add(&state, body, &create_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn update(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UpdatePostBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let update_by = get_user_name(&state, user.user_id).await;
  PostService::update(&state, body, &update_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn remove(
  State(state): State<AppState>,
  Path(post_ids): Path<String>,
) -> AppResult<ApiResponse<()>> {
  let ids: Vec<i64> = post_ids
    .split(',')
    .filter_map(|s| s.trim().parse().ok())
    .collect();
  PostService::remove(&state, ids).await?;
  Ok(ApiResponse::ok())
}

pub async fn export(
  State(state): State<AppState>,
  qadmin_core::extract::QsForm(query): qadmin_core::extract::QsForm<PostListQuery>,
) -> Result<impl axum::response::IntoResponse, AppError> {
  let posts = PostService::list_all(&state, &query).await?;
  let headers = &["岗位ID", "岗位编码", "岗位名称", "排序", "状态"];
  let rows: Vec<Vec<String>> = posts
    .iter()
    .map(|p| {
      vec![
        p.post_id.to_string(),
        p.post_code.clone(),
        p.post_name.clone(),
        p.post_sort.to_string(),
        p.status.clone(),
      ]
    })
    .collect();
  let data = qadmin_core::excel::write_csv(headers, &rows);
  Ok(qadmin_core::excel::CsvDownload {
    filename: "posts.csv".to_string(),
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
