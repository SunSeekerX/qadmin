use axum::extract::{Path, Query, State};

use qadmin_core::error::AppResult;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;

use crate::monitor_dto::{OnlineListQuery, OnlineUser};
use crate::mon_online_service::OnlineService;

pub async fn list(
  State(state): State<AppState>,
  Query(query): Query<OnlineListQuery>,
) -> AppResult<ApiResponse<PageData<OnlineUser>>> {
  let result = OnlineService::list(&state, &query).await?;
  let total = result.len() as u64;
  Ok(ApiResponse::success(PageData::new(result, total)))
}

pub async fn force_logout(
  State(state): State<AppState>,
  Path(token_id): Path<String>,
) -> AppResult<ApiResponse<()>> {
  OnlineService::force_logout(&state, &token_id).await?;
  Ok(ApiResponse::ok())
}
