use axum::Json;
use axum::extract::{Query, State};
use axum::Extension;
use axum::http::HeaderMap;
use fred::interfaces::KeysInterface;
use sea_orm::{ColumnTrait, QueryFilter};
use serde::Deserialize;
use serde_json::json;

use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::redis_keys;
use qadmin_core::response::ApiResponse;
use qadmin_infra::app_state::AppState;
use qadmin_infra::slow_query::slow_queries;
use qadmin_mod_system::entities::sys_config;
use qadmin_mod_system::sys_config_service::ConfigService;

use crate::mon_worker_service::{current_realtime, worker_id};
use crate::mon_dashboard_service::DashboardService;

const DIAG_KEY_CONFIG: &str = "mon_diag_api_key";

pub async fn realtime(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  Ok(ApiResponse::success(current_realtime(&state).await))
}

pub async fn get_diag_key(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let key = ConfigService::by_key(&state, DIAG_KEY_CONFIG).await?;
  Ok(ApiResponse::success(json!({ "key": key })))
}

pub async fn report(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let realtime = current_realtime(&state).await;
  let metrics = DashboardService::get_process_metrics(&state).await;
  let mysql = DashboardService::get_mysql_status(&state).await?;
  let redis = DashboardService::get_redis_info(&state).await?;
  Ok(ApiResponse::success(json!({
    "generatedAt": chrono::Utc::now().to_rfc3339(),
    "realtime": realtime,
    "metrics": metrics,
    "mysql": mysql,
    "redis": redis,
    "slowQueries": slow_queries().get_all(),
    "redisSlowLog": [],
    "hint": "cpuPercent/eventLoopUtilization 异常时，NestJS 可继续用 cpu-profile?seconds=10 采样定位函数级热点；Rust 当前仅提供 report/realtime。"
  })))
}

pub async fn regenerate_diag_key(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  use sea_orm::{ActiveModelTrait, EntityTrait, Set};

  let key = format!(
    "diag_{}",
    rand::random::<[u8; 24]>()
      .iter()
      .map(|byte| format!("{byte:02x}"))
      .collect::<String>(),
  );
  let operator: String = state
    .redis
    .get::<Option<String>, _>(&qadmin_core::redis_keys::admin_name(user.user_id))
    .await
    .unwrap_or(None)
    .unwrap_or_else(|| "admin".to_string());
  let now = qadmin_core::time_utils::now_utc();
  let existing: Option<sys_config::Model> = sys_config::Entity::find()
    .filter(sys_config::Column::ConfigKey.eq(DIAG_KEY_CONFIG))
    .one(&state.db_admin)
    .await
    .db_err()?;
  if let Some(existing) = existing {
    let mut active: sys_config::ActiveModel = existing.into();
    active.config_value = Set(key.clone());
    active.update_by = Set(Some(operator));
    active.update_time = Set(now);
    active.update(&state.db_admin).await.db_err()?;
  } else {
    let model = sys_config::ActiveModel {
      config_name: Set("AI 诊断接口访问 Key".to_string()),
      config_key: Set(DIAG_KEY_CONFIG.to_string()),
      config_value: Set(key.clone()),
      config_type: Set("Y".to_string()),
      create_by: Set(Some(operator.clone())),
      update_by: Set(Some(operator)),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(Some("持有者可免登录访问 /api/monitor/diag/*".to_string())),
      ..Default::default()
    };
    sys_config::Entity::insert(model).exec(&state.db_admin).await.db_err()?;
  }
  // 失效 Redis 缓存，确保下次 by_key 读到新值
  let cache_key = redis_keys::sys_config(DIAG_KEY_CONFIG);
  let _: () = state.redis.del(&cache_key).await.unwrap_or(());
  Ok(ApiResponse::success(json!({ "key": key })))
}

// ========== CPU Profile ==========

#[derive(Deserialize)]
pub struct CpuProfileQuery {
  pub seconds: Option<u64>,
  pub top: Option<u64>,
}

static CPU_PROFILE_LOCK: std::sync::atomic::AtomicBool = std::sync::atomic::AtomicBool::new(false);

pub async fn cpu_profile(
  State(_state): State<AppState>,
  Query(query): Query<CpuProfileQuery>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let seconds = query.seconds.unwrap_or(10).clamp(1, 60);
  let top = query.top.unwrap_or(20);

  // 防止并发采样
  if CPU_PROFILE_LOCK.swap(true, std::sync::atomic::Ordering::SeqCst) {
    return Err(AppError::BadRequest("已有 CPU 采样进行中，请稍后再试".into()));
  }

  let start = std::time::Instant::now();
  tokio::time::sleep(std::time::Duration::from_secs(seconds)).await;
  let elapsed_ms = start.elapsed().as_millis() as u64;

  CPU_PROFILE_LOCK.store(false, std::sync::atomic::Ordering::SeqCst);

  // Rust 没有内置 CPU profiler，返回进程级指标（对齐 Go pprof 同语义）
  let pid = std::process::id();
  let mut rss = 0u64;
  let mut cpu_percent = 0.0f64;
  if let Ok(current_pid) = sysinfo::get_current_pid() {
    let mut sys = sysinfo::System::new_all().map_err(|e| AppError::Internal(format!("系统信息读取失败: {e}")))?;
    sys.refresh_all();
    if let Some(proc_info) = sys.process(current_pid) {
      rss = proc_info.memory();
      cpu_percent = proc_info.cpu_usage() as f64;
    }
  }

  Ok(ApiResponse::success(json!({
    "workerId": worker_id(),
    "pid": pid,
    "seconds": seconds,
    "top": top,
    "totalMs": elapsed_ms,
    "rssBytes": rss,
    "cpuPercent": cpu_percent,
    "note": "Rust 无内置 CPU profiler，返回进程级指标；如需函数级采样请使用 perf/flamegraph 等外部工具"
  })))
}

pub async fn diag_index(
  State(state): State<AppState>,
  headers: HeaderMap,
) -> AppResult<Json<serde_json::Value>> {
  assert_diag_key(&state, &headers).await?;
  Ok(Json(json!({
    "service": "qadmin 系统性能诊断接口（Rust worker 进程内视角）",
    "usage": "所有端点都在请求头带 X-Diag-Key:<诊断Key>。多 worker 部署下请求随机落在某个 worker，响应中的 workerId 标识来源，重复请求可覆盖其他 worker",
    "endpoints": [
      {
        "path": format!("{}/monitor/diag/report", state.config.app.api_prefix),
        "desc": "综合诊断报告(JSON)：实时 CPU、进程指标、MySQL/Redis 状态、慢查询摘要。排查问题先看这个"
      },
      {
        "path": format!("{}/monitor/diag/realtime", state.config.app.api_prefix),
        "desc": "1 秒窗口实测：真实 CPU%、内存、运行时长。Rust 当前 eventLoopUtilization 固定为 null"
      }
    ]
  })))
}

pub async fn diag_realtime(
  State(state): State<AppState>,
  headers: HeaderMap,
) -> AppResult<Json<serde_json::Value>> {
  assert_diag_key(&state, &headers).await?;
  Ok(Json(current_realtime(&state).await))
}

pub async fn diag_report(
  State(state): State<AppState>,
  headers: HeaderMap,
) -> AppResult<Json<serde_json::Value>> {
  assert_diag_key(&state, &headers).await?;
  let realtime = current_realtime(&state).await;
  let metrics = DashboardService::get_process_metrics(&state).await;
  let mysql = DashboardService::get_mysql_status(&state).await?;
  let redis = DashboardService::get_redis_info(&state).await?;
  Ok(Json(json!({
    "generatedAt": chrono::Utc::now().to_rfc3339(),
    "realtime": realtime,
    "metrics": metrics,
    "mysql": mysql,
    "redis": redis,
    "slowQueries": slow_queries().get_all(),
    "redisSlowLog": [],
    "hint": "cpuPercent/eventLoopUtilization 异常时，NestJS 可继续用 cpu-profile?seconds=10 采样定位函数级热点；Rust 当前仅提供 report/realtime。"
  })))
}

fn assert_diag_key_enabled(state: &AppState) -> AppResult<()> {
  if !state.config.app.mon_diag_public_enabled {
    return Err(AppError::NotFound("接口不存在".into()));
  }
  Ok(())
}

async fn read_diag_key(state: &AppState) -> AppResult<String> {
  ConfigService::by_key(state, DIAG_KEY_CONFIG).await
}

fn read_header_diag_key(headers: &HeaderMap) -> String {
  headers
    .get("x-diag-key")
    .and_then(|value| value.to_str().ok())
    .unwrap_or_default()
    .to_string()
}

fn assert_diag_key_value(expected: &str, actual: &str) -> AppResult<()> {
  if expected.is_empty() || actual.is_empty() || actual != expected {
    return Err(AppError::Unauthorized("诊断 Key 无效或未配置".into()));
  }
  Ok(())
}

async fn assert_diag_key(state: &AppState, headers: &HeaderMap) -> AppResult<()> {
  assert_diag_key_enabled(state)?;
  let expected = read_diag_key(state).await?;
  let actual = read_header_diag_key(headers);
  assert_diag_key_value(&expected, &actual)
}
