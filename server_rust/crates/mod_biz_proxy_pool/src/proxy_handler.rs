// 代理池模块 Handler
// 对标 NestJS: server/src/modules_biz/proxy_pool/proxy_pool.controller.ts

use std::collections::HashMap;
use std::sync::Arc;
use std::sync::atomic::Ordering;

use axum::extract::{Path, Query, State};
use axum::http::StatusCode;
use axum::response::{IntoResponse, Response};
use axum::{Extension, Json};
use tokio_stream::wrappers::ReceiverStream;
use validator::Validate;

use fred::prelude::*;

use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::redis_keys;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;
use qadmin_mod_base_tenant::tenant_context;

use crate::entities::biz_proxy;
use crate::proxy_dto::*;
use crate::proxy_pool_sync::{ProxyPoolState, SHARD_ID};
use crate::proxy_service::ProxyService;
use crate::proxy_stress_service::ProxyStressService;

// ========== 代理 CRUD ==========

// GET /proxy/init
pub async fn init(State(state): State<AppState>) -> AppResult<ApiResponse<InitDataResult>> {
  let result = ProxyService::get_init_data(&state).await?;
  Ok(ApiResponse::success(result))
}

// GET /proxy/list
pub async fn list(
  State(state): State<AppState>,
  Query(query): Query<QueryProxyParams>,
) -> AppResult<ApiResponse<PageData<biz_proxy::Model>>> {
  let (rows, total) = ProxyService::find_all(&state, &query).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

// GET /proxy/:id
pub async fn get_by_id(
  State(state): State<AppState>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<biz_proxy::Model>> {
  let proxy = ProxyService::find_by_id(&state, id).await?;
  Ok(ApiResponse::success(proxy))
}

// POST /proxy
pub async fn create(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Extension(proxy_pool): Extension<Arc<ProxyPoolState>>,
  Json(body): Json<CreateProxyBody>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let create_by = get_user_name(&state, user.user_id).await;
  let proxy = ProxyService::create(&state, body, &create_by).await?;
  proxy_pool.notify_config_changed().await;
  Ok(ApiResponse::success_with_msg(
    serde_json::json!({ "id": proxy.id, "message": "创建成功" }),
    "创建成功",
  ))
}

// POST /proxy/batch
pub async fn create_many(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Extension(proxy_pool): Extension<Arc<ProxyPoolState>>,
  Json(body): Json<BatchCreateProxyBody>,
) -> AppResult<ApiResponse<BatchCreateResult>> {
  let create_by = get_user_name(&state, user.user_id).await;
  let result = ProxyService::create_many(&state, body.items, &create_by).await?;
  proxy_pool.notify_config_changed().await;
  Ok(ApiResponse::success(result))
}

// PUT /proxy/:id
pub async fn update(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Extension(proxy_pool): Extension<Arc<ProxyPoolState>>,
  Path(id): Path<i32>,
  Json(body): Json<UpdateProxyBody>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let update_by = get_user_name(&state, user.user_id).await;
  ProxyService::update(&state, id, body, &update_by).await?;
  proxy_pool.notify_config_changed().await;
  Ok(ApiResponse::success_with_msg(
    serde_json::json!({ "message": "更新成功" }),
    "Ok",
  ))
}

// DELETE /proxy/:id
pub async fn delete(
  State(state): State<AppState>,
  Extension(proxy_pool): Extension<Arc<ProxyPoolState>>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  ProxyService::delete(&state, id).await?;
  proxy_pool.notify_config_changed().await;
  Ok(ApiResponse::success_with_msg(
    serde_json::json!({ "message": "删除成功" }),
    "Ok",
  ))
}

// DELETE /proxy/batch/:ids
pub async fn delete_many(
  State(state): State<AppState>,
  Extension(proxy_pool): Extension<Arc<ProxyPoolState>>,
  Path(ids): Path<String>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let id_vec: Vec<i32> = ids
    .split(',')
    .filter_map(|s| s.trim().parse().ok())
    .collect();
  let count = id_vec.len();
  ProxyService::delete_many(&state, id_vec).await?;
  proxy_pool.notify_config_changed().await;
  Ok(ApiResponse::success(
    serde_json::json!({ "deleted": count, "message": format!("已删除 {count} 个代理") }),
  ))
}

// ========== 健康检查 ==========

// POST /proxy/health-check/all
pub async fn health_check_all(
  Extension(proxy_pool): Extension<Arc<ProxyPoolState>>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let started = proxy_pool.try_check_all_proxies(false).await;
  Ok(ApiResponse::success(serde_json::json!({
    "started": started,
    "message": if started { "健康检查完成" } else { "已有健康检查在进行中" },
  })))
}

// POST /proxy/:id/health-check
pub async fn health_check(
  State(state): State<AppState>,
  Extension(proxy_pool): Extension<Arc<ProxyPoolState>>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<HealthCheckResult>> {
  let result = ProxyService::check_proxy_by_id(&state, id).await?;
  // 条件性更新运行态（只在状态真正变化时广播，对齐 NestJS onHealthChanged）
  proxy_pool.on_health_changed(id, result.healthy).await;
  Ok(ApiResponse::success(result))
}

// GET /proxy/:id/health-history
pub async fn get_health_history(
  State(state): State<AppState>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<Vec<HealthHistoryEntry>>> {
  let history = ProxyService::get_health_history(&state, id).await?;
  Ok(ApiResponse::success(history))
}

// DELETE /proxy/:id/health-history
pub async fn clear_health_history(
  State(state): State<AppState>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  ProxyService::clear_health_history(&state, id).await?;
  Ok(ApiResponse::success(serde_json::json!({ "message": "操作成功" })))
}

// POST /proxy/:id/quality-check
pub async fn quality_check(
  State(state): State<AppState>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<QualityCheckResult>> {
  let result = ProxyService::check_proxy_quality(&state, id).await?;
  Ok(ApiResponse::success(result))
}

// POST /proxy/batch-check
pub async fn batch_check_urls(
  State(_state): State<AppState>,
  Json(body): Json<BatchCheckUrlsBody>,
) -> AppResult<ApiResponse<BatchCheckUrlsResult>> {
  let result = ProxyService::check_urls(body.urls).await?;
  Ok(ApiResponse::success(result))
}

// ========== 健康检查配置 ==========

// GET /proxy/config/health-check
pub async fn get_health_check_config(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<HealthCheckConfig>> {
  let config = ProxyService::get_config(&state).await?;
  Ok(ApiResponse::success(config))
}

// PUT /proxy/config/health-check
pub async fn update_health_check_config(
  State(state): State<AppState>,
  Extension(proxy_pool): Extension<Arc<ProxyPoolState>>,
  Json(body): Json<UpdateHealthCheckConfigBody>,
) -> AppResult<ApiResponse<HealthCheckConfig>> {
  let config = ProxyService::update_config(&state, body).await?;
  proxy_pool.notify_config_changed().await;
  Ok(ApiResponse::success(config))
}

// ========== 分组管理 ==========

// GET /proxy/group/list
pub async fn list_groups(State(state): State<AppState>) -> AppResult<ApiResponse<GroupsData>> {
  let groups = ProxyService::find_all_groups(&state).await?;
  Ok(ApiResponse::success(GroupsData { rows: groups }))
}

// POST /proxy/group
pub async fn create_group(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Extension(proxy_pool): Extension<Arc<ProxyPoolState>>,
  Json(body): Json<CreateProxyGroupBody>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let create_by = get_user_name(&state, user.user_id).await;
  let group = ProxyService::create_group(&state, body, &create_by).await?;
  proxy_pool.notify_config_changed().await;
  Ok(ApiResponse::success_with_msg(
    serde_json::json!({ "id": group.id, "message": "创建成功" }),
    "创建成功",
  ))
}

// PUT /proxy/group/:id
pub async fn update_group(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Extension(proxy_pool): Extension<Arc<ProxyPoolState>>,
  Path(id): Path<i32>,
  Json(body): Json<UpdateProxyGroupBody>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let update_by = get_user_name(&state, user.user_id).await;
  ProxyService::update_group(&state, id, body, &update_by).await?;
  proxy_pool.notify_config_changed().await;
  Ok(ApiResponse::success_with_msg(
    serde_json::json!({ "message": "更新成功" }),
    "Ok",
  ))
}

// DELETE /proxy/group/:id
pub async fn delete_group(
  State(state): State<AppState>,
  Extension(proxy_pool): Extension<Arc<ProxyPoolState>>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let lock_token = proxy_pool.acquire_group_write_lock().await?;
  let result = ProxyService::delete_group(&state, id).await;
  proxy_pool.release_group_write_lock(&lock_token).await;
  result?;
  proxy_pool.notify_config_changed().await;
  Ok(ApiResponse::success_with_msg(
    serde_json::json!({ "message": "删除成功" }),
    "Ok",
  ))
}

// GET /proxy/:id/groups
pub async fn get_proxy_groups(
  State(state): State<AppState>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let group_ids = ProxyService::get_proxy_group_ids(&state, id).await?;
  Ok(ApiResponse::success(
    serde_json::json!(group_ids),
  ))
}

// POST /proxy/groups/batch
pub async fn get_proxies_groups(
  State(state): State<AppState>,
  Json(body): Json<BatchProxyIdsBody>,
) -> AppResult<ApiResponse<HashMap<i32, Vec<i32>>>> {
  let map = ProxyService::get_proxies_group_ids(&state, body.proxy_ids).await?;
  Ok(ApiResponse::success(map))
}

// PUT /proxy/:id/groups
pub async fn set_proxy_groups(
  State(state): State<AppState>,
  Extension(proxy_pool): Extension<Arc<ProxyPoolState>>,
  Path(id): Path<i32>,
  Json(body): Json<SetProxyGroupsBody>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let lock_token = proxy_pool.acquire_group_write_lock().await?;
  let result = ProxyService::set_proxy_groups(&state, id, body.group_ids).await;
  proxy_pool.release_group_write_lock(&lock_token).await;
  result?;
  proxy_pool.notify_config_changed().await;
  Ok(ApiResponse::success(serde_json::json!({ "message": "操作成功" })))
}

// ========== 辅助 ==========

async fn get_user_name(state: &AppState, user_id: i64) -> String {
  let key = redis_keys::admin_name(user_id);
  state
    .redis
    .get::<Option<String>, _>(&key)
    .await
    .unwrap_or(None)
    .unwrap_or_else(|| "admin".to_string())
}

// ========== 调试接口 ==========

// GET /proxy/route-stats — 路由表摘要（对齐 NestJS 响应格式）
pub async fn route_stats(
  Extension(proxy_pool): Extension<Arc<ProxyPoolState>>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let runtime = proxy_pool.runtime.read().await;
  let mut stats = runtime.get_route_stats(tenant_context::tenant_filter_id());
  let version = proxy_pool.local_version.load(Ordering::Relaxed);
  if let Some(obj) = stats.as_object_mut() {
    obj.insert("workerId".into(), serde_json::json!(*SHARD_ID));
    obj.insert("version".into(), serde_json::json!(version));
  }
  Ok(ApiResponse::success(stats))
}

// GET /proxy/:id/context-stats — 单个代理的 context 统计（对齐 NestJS 响应格式）
pub async fn context_stats(
  Path(id): Path<i32>,
  Extension(proxy_pool): Extension<Arc<ProxyPoolState>>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let mut runtime = proxy_pool.runtime.write().await;
  let contexts = runtime.get_context_stats(id, tenant_context::tenant_filter_id());
  Ok(ApiResponse::success(serde_json::json!({
    "workerId": *SHARD_ID,
    "stats": contexts,
  })))
}

// ========== 压测 ==========

// POST /proxy/stress-test
pub async fn stress_test_start(
  State(state): State<AppState>,
  Json(body): Json<StressTestRequestBody>,
) -> AppResult<ApiResponse<StressStartResult>> {
  let result = ProxyStressService::start_task(&state, body).await?;
  Ok(ApiResponse::success(result))
}

// GET /proxy/stress-test/tasks
pub async fn stress_test_tasks(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<Vec<serde_json::Value>>> {
  Ok(ApiResponse::success(ProxyStressService::list_tasks(&state).await?))
}

#[derive(Debug, serde::Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct StressStreamQuery {
  pub ticket: Option<String>,
}

// GET /proxy/stress-test/stream/:taskId
pub async fn stress_test_stream(
  State(state): State<AppState>,
  Path(task_id): Path<String>,
  Query(query): Query<StressStreamQuery>,
) -> AppResult<Response> {
  let task_data = ProxyStressService::get_task_data(&state, &task_id).await?;
  let Some(status) = task_data.get("status") else {
    return Ok((StatusCode::NOT_FOUND, Json(serde_json::json!({ "error": "任务不存在" }))).into_response());
  };
  if query.ticket.as_deref() != task_data.get("ticket").map(|v| v.as_str()) {
    return Ok((StatusCode::FORBIDDEN, Json(serde_json::json!({ "error": "ticket 无效" }))).into_response());
  }

  let (tx, rx) = tokio::sync::mpsc::channel::<Result<String, std::io::Error>>(64);
  let connected = serde_json::json!({ "type": "connected", "data": { "taskId": &task_id, "status": status } }).to_string();
  let _ = tx.send(Ok(format!("data: {connected}\n\n"))).await;

  if matches!(status.as_str(), "done" | "error" | "stopped") {
    if let Some(result) = task_data.get("result") {
      let _ = tx.send(Ok(format!("data: {}\n\n", serde_json::json!({ "type": status, "data": serde_json::from_str::<serde_json::Value>(result).unwrap_or(serde_json::Value::Null) })))).await;
    } else if let Some(error) = task_data.get("error") {
      let _ = tx.send(Ok(format!("data: {}\n\n", serde_json::json!({ "type": status, "data": { "error": error } })))).await;
    }
  } else {
    let mut event_rx = ProxyStressService::subscribe_task(&state, &task_id).await?;
    let recheck_data = ProxyStressService::get_task_data(&state, &task_id).await?;
    if let Some(recheck_status) = recheck_data.get("status") {
      if matches!(recheck_status.as_str(), "done" | "error" | "stopped") {
        if let Some(result) = recheck_data.get("result") {
          let _ = tx.send(Ok(format!("data: {}\n\n", serde_json::json!({ "type": recheck_status, "data": serde_json::from_str::<serde_json::Value>(result).unwrap_or(serde_json::Value::Null) })))).await;
        } else if let Some(error) = recheck_data.get("error") {
          let _ = tx.send(Ok(format!("data: {}\n\n", serde_json::json!({ "type": recheck_status, "data": { "error": error } })))).await;
        }
        return Ok(
          Response::builder()
            .header("content-type", "text/event-stream")
            .header("cache-control", "no-cache")
            .header("connection", "keep-alive")
            .header("x-accel-buffering", "no")
            .body(axum::body::Body::from_stream(ReceiverStream::new(rx)))
            .unwrap_or_else(|_| StatusCode::INTERNAL_SERVER_ERROR.into_response()),
        );
      }
    }
    let tx_clone = tx.clone();
    tokio::spawn(async move {
      while let Some(payload) = event_rx.recv().await {
        if tx_clone.send(Ok(format!("data: {payload}\n\n"))).await.is_err() { break }
        if serde_json::from_str::<serde_json::Value>(&payload)
          .ok()
          .and_then(|value| value.get("type").and_then(|t| t.as_str()).map(|s| s.to_string()))
          .is_some_and(|event_type| matches!(event_type.as_str(), "done" | "error" | "stopped"))
        {
          break;
        }
      }
    });
  }

  Ok(
    Response::builder()
      .header("content-type", "text/event-stream")
      .header("cache-control", "no-cache")
      .header("connection", "keep-alive")
      .header("x-accel-buffering", "no")
      .body(axum::body::Body::from_stream(ReceiverStream::new(rx)))
      .unwrap_or_else(|_| StatusCode::INTERNAL_SERVER_ERROR.into_response()),
  )
}

// POST /proxy/stress-test/stop/:taskId
pub async fn stress_test_stop(
  State(state): State<AppState>,
  Path(task_id): Path<String>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  if let Some(message) = ProxyStressService::stop_task(&state, &task_id).await? {
    return Ok(ApiResponse::success(serde_json::json!({ "message": message })));
  }
  Ok(ApiResponse::success(serde_json::json!({ "message": "已停止" })))
}

// GET /proxy/stress-test/targets
pub async fn stress_test_targets() -> AppResult<ApiResponse<Vec<PresetTarget>>> {
  Ok(ApiResponse::success(ProxyStressService::preset_targets()))
}
