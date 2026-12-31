use axum::extract::State;
use serde::Serialize;

use qadmin_core::error::AppResult;
use qadmin_core::response::ApiResponse;
use qadmin_infra::app_state::AppState;

use crate::mon_dashboard_service::{
  DashboardService, MysqlStatus, ProcessMetrics, RedisInfo, RedisStatus,
};
use crate::mon_server_handler::{ServerInfo, build_server_info};
use crate::mon_worker_service::WorkerRegistryService;

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct DashboardData {
  pub server: ServerInfo,
  pub mysql: MysqlStatus,
  pub redis: RedisStatus,
  pub process: ProcessMetrics,
  pub cluster: serde_json::Value,
}

pub async fn index(State(state): State<AppState>) -> AppResult<ApiResponse<DashboardData>> {
  Ok(ApiResponse::success(snapshot(&state).await?))
}

pub(crate) async fn snapshot(state: &AppState) -> AppResult<DashboardData> {
  // 系统信息（CPU、内存、磁盘、Node）
  let server = build_server_info()?;

  // MySQL + Redis 状态 + 进程指标（并行）
  let (mysql_status, redis_info, process) = tokio::join!(
    DashboardService::get_mysql_status(&state),
    DashboardService::get_redis_info(&state),
    DashboardService::get_process_metrics(&state),
  );

  // 集群指标
  let cluster = WorkerRegistryService::get_all_worker_metrics(&state.redis).await;

  Ok(DashboardData {
    server,
    mysql: mysql_status.unwrap_or_else(|_| MysqlStatus {
      version: "Unknown".to_string(),
      uptime: "Unknown".to_string(),
      uptime_seconds: 0,
      connections: 0,
      max_connections: 0,
      threads_running: 0,
      queries: 0,
      slow_queries: 0,
      table_count: 0,
    }),
    redis: redis_info.unwrap_or_else(|_| RedisStatus {
      db_size: 0,
      command_stats: vec![],
      info: RedisInfo {
        redis_version: "Unknown".to_string(),
        redis_mode: String::new(),
        tcp_port: String::new(),
        connected_clients: String::new(),
        uptime_in_days: String::new(),
        used_memory_human: String::new(),
        maxmemory_human: "0B".to_string(),
        instantaneous_input_kbps: String::new(),
        instantaneous_output_kbps: String::new(),
      },
    }),
    process,
    cluster: serde_json::to_value(&cluster).unwrap_or_default(),
  })
}
