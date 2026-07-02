use axum::extract::{Path, State};
use serde_json::Value;

use qadmin_core::error::AppResult;
use qadmin_core::response::ApiResponse;
use qadmin_infra::app_state::AppState;

use crate::mon_cache_service::{CacheCategory, CacheService};

pub async fn redis_info(State(state): State<AppState>) -> AppResult<ApiResponse<Value>> {
  Ok(ApiResponse::success(
    CacheService::get_redis_info(&state).await?,
  ))
}

pub async fn get_names() -> AppResult<ApiResponse<&'static [CacheCategory]>> {
  Ok(ApiResponse::success(CacheService::get_names()))
}

pub async fn get_keys(
  State(state): State<AppState>,
  Path(cache_name): Path<String>,
) -> AppResult<ApiResponse<Vec<String>>> {
  Ok(ApiResponse::success(
    CacheService::get_keys(&state, &cache_name).await?,
  ))
}

pub async fn get_value(
  State(state): State<AppState>,
  Path((cache_name, cache_key)): Path<(String, String)>,
) -> AppResult<ApiResponse<Value>> {
  Ok(ApiResponse::success(
    CacheService::get_value(&state, &cache_name, &cache_key).await?,
  ))
}

pub async fn clear_cache_name(
  State(state): State<AppState>,
  Path(cache_name): Path<String>,
) -> AppResult<ApiResponse<()>> {
  CacheService::clear_cache_name(&state, &cache_name).await?;
  Ok(ApiResponse::ok())
}

pub async fn clear_cache_key(
  State(state): State<AppState>,
  Path(cache_key): Path<String>,
) -> AppResult<ApiResponse<()>> {
  CacheService::clear_cache_key(&state, &cache_key).await?;
  Ok(ApiResponse::ok())
}

pub async fn clear_cache_all(State(state): State<AppState>) -> AppResult<ApiResponse<()>> {
  CacheService::clear_cache_all(&state).await?;
  Ok(ApiResponse::ok())
}
