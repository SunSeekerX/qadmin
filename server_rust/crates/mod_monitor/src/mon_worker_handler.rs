use std::sync::Arc;

use axum::extract::{Query, State};
use serde::Deserialize;

use qadmin_core::error::AppResult;
use qadmin_core::response::ApiResponse;
use qadmin_infra::app_state::AppState;

use crate::mon_worker_service::{
  AllWorkerMetrics, TrendSampler, WorkerInfo, WorkerRegistryService, worker_id,
};

// ========== 查询参数 ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TrendsQuery {
  pub worker_id: Option<String>,
}

// ========== 处理函数 ==========

pub async fn worker_list(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<Vec<WorkerInfo>>> {
  let list = WorkerRegistryService::get_worker_list(&state.redis).await;
  Ok(ApiResponse::success(list))
}

pub async fn worker_metrics(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<AllWorkerMetrics>> {
  let metrics = WorkerRegistryService::get_all_worker_metrics(&state.redis).await;
  Ok(ApiResponse::success(metrics))
}

pub async fn worker_trends(
  State(state): State<AppState>,
  trend_sampler: axum::extract::Extension<Arc<TrendSampler>>,
  Query(query): Query<TrendsQuery>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let current_wid = worker_id().to_string();

  match query.worker_id.as_deref() {
    // 不传 -> 本 worker 本地数据
    None => {
      let trends = trend_sampler.get_trends().await;
      Ok(ApiResponse::success(serde_json::to_value(&trends).unwrap_or_default()))
    }
    // 'all' -> 从 Redis 读所有 worker
    Some("all") => {
      let online_workers = WorkerRegistryService::get_online_workers(&state.redis).await;
      let other_workers: Vec<String> = online_workers
        .iter()
        .filter(|w| **w != current_wid)
        .cloned()
        .collect();
      let mut remote_trends =
        WorkerRegistryService::get_remote_trends(&state.redis, &other_workers).await;
      // 当前 worker 用本地实时数据
      remote_trends.insert(current_wid, trend_sampler.get_trends().await);
      Ok(ApiResponse::success(serde_json::to_value(&remote_trends).unwrap_or_default()))
    }
    // 指定 workerId
    Some(target_wid) => {
      if target_wid == current_wid {
        let trends = trend_sampler.get_trends().await;
        Ok(ApiResponse::success(serde_json::to_value(&trends).unwrap_or_default()))
      } else {
        let result =
          WorkerRegistryService::get_remote_trends(&state.redis, &[target_wid.to_string()])
            .await;
        let value = result
          .get(target_wid)
          .map(|t| serde_json::to_value(t).unwrap_or_default())
          .unwrap_or(serde_json::Value::Null);
        Ok(ApiResponse::success(value))
      }
    }
  }
}
