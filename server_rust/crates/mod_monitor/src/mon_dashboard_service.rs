use fred::prelude::*;
use fred::types::InfoKind;
use sea_orm::*;
use serde::Serialize;

use qadmin_core::error::{AppError, AppResult};
use qadmin_infra::app_state::AppState;

// ========== MySQL 状态 ==========

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct MysqlStatus {
  pub version: String,
  pub uptime: String,
  pub uptime_seconds: u64,
  pub connections: u64,
  pub max_connections: u64,
  pub threads_running: u64,
  pub queries: u64,
  pub slow_queries: u64,
  pub table_count: u64,
}

pub struct DashboardService;

impl DashboardService {
  pub async fn get_mysql_status(state: &AppState) -> AppResult<MysqlStatus> {
    // 版本
    let version_row = state
      .db_admin
      .query_one_raw(Statement::from_string(
        DbBackend::MySql,
        "SELECT VERSION() as version".to_string(),
      ))
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;
    let version = version_row
      .and_then(|r| r.try_get::<String>("", "version").ok())
      .unwrap_or_else(|| "Unknown".to_string());

    // 批量查询 SHOW STATUS
    let status_sql = "SHOW STATUS WHERE Variable_name IN (\
            'Uptime','Threads_connected','Threads_running','Questions','Slow_queries'\
        )";
    let status_rows = state
      .db_admin
      .query_all_raw(Statement::from_string(
        DbBackend::MySql,
        status_sql.to_string(),
      ))
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;
    let mut status_map = std::collections::HashMap::new();
    for row in &status_rows {
      let name = row
        .try_get::<String>("", "Variable_name")
        .unwrap_or_default();
      let val = row.try_get::<String>("", "Value").unwrap_or_default();
      status_map.insert(name, val.parse::<u64>().unwrap_or(0));
    }

    // max_connections（SHOW VARIABLES）
    let max_conn_row = state
      .db_admin
      .query_one_raw(Statement::from_string(
        DbBackend::MySql,
        "SHOW VARIABLES LIKE 'max_connections'".to_string(),
      ))
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;
    let max_connections = max_conn_row
      .and_then(|r| r.try_get::<String>("", "Value").ok())
      .and_then(|v| v.parse::<u64>().ok())
      .unwrap_or(0);

    // 表数量
    let table_count_row = state
      .db_admin
      .query_one_raw(Statement::from_string(
        DbBackend::MySql,
        "SELECT COUNT(*) as cnt FROM information_schema.tables WHERE table_schema = DATABASE()"
          .to_string(),
      ))
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;
    let table_count = table_count_row
      .and_then(|r| r.try_get::<i64>("", "cnt").ok())
      .unwrap_or(0) as u64;

    // 运行时间格式化
    let uptime_seconds = *status_map.get("Uptime").unwrap_or(&0);
    let days = uptime_seconds / 86400;
    let hours = (uptime_seconds % 86400) / 3600;
    let minutes = (uptime_seconds % 3600) / 60;
    let uptime = format!("{}天{}小时{}分钟", days, hours, minutes);

    Ok(MysqlStatus {
      version,
      uptime,
      uptime_seconds,
      connections: *status_map.get("Threads_connected").unwrap_or(&0),
      max_connections,
      threads_running: *status_map.get("Threads_running").unwrap_or(&0),
      queries: *status_map.get("Questions").unwrap_or(&0),
      slow_queries: *status_map.get("Slow_queries").unwrap_or(&0),
      table_count,
    })
  }
}

// ========== Redis 状态 ==========

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct RedisStatus {
  pub db_size: u64,
  pub command_stats: Vec<CommandStat>,
  pub info: RedisInfo,
}

#[derive(Debug, Serialize)]
pub struct CommandStat {
  pub name: String,
  pub value: u64,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "snake_case")]
pub struct RedisInfo {
  pub redis_version: String,
  pub redis_mode: String,
  pub tcp_port: String,
  pub connected_clients: String,
  pub uptime_in_days: String,
  pub used_memory_human: String,
  pub maxmemory_human: String,
  pub instantaneous_input_kbps: String,
  pub instantaneous_output_kbps: String,
}

// 从 INFO 输出中提取指定 key 的值
fn parse_redis_info_value(info: &str, key: &str) -> String {
  for line in info.lines() {
    let line = line.trim();
    if let Some(rest) = line.strip_prefix(key) {
      if let Some(val) = rest.strip_prefix(':') {
        return val.trim().to_string();
      }
    }
  }
  String::new()
}

impl DashboardService {
  pub async fn get_redis_info(state: &AppState) -> AppResult<RedisStatus> {
    // INFO 命令
    let info: String = state
      .redis
      .info(None::<InfoKind>)
      .await
      .map_err(|e| AppError::Cache(e.to_string()))?;

    // DBSIZE
    let db_size: u64 = state
      .redis
      .dbsize()
      .await
      .map_err(|e| AppError::Cache(e.to_string()))?;

    let hits = parse_redis_info_value(&info, "keyspace_hits")
      .parse::<u64>()
      .unwrap_or(0);
    let misses = parse_redis_info_value(&info, "keyspace_misses")
      .parse::<u64>()
      .unwrap_or(0);

    Ok(RedisStatus {
      db_size,
      command_stats: vec![
        CommandStat {
          name: "命中成功".to_string(),
          value: hits,
        },
        CommandStat {
          name: "命中失败".to_string(),
          value: misses,
        },
      ],
      info: RedisInfo {
        redis_version: parse_redis_info_value(&info, "redis_version"),
        redis_mode: parse_redis_info_value(&info, "redis_mode"),
        tcp_port: parse_redis_info_value(&info, "tcp_port"),
        connected_clients: parse_redis_info_value(&info, "connected_clients"),
        uptime_in_days: parse_redis_info_value(&info, "uptime_in_days"),
        used_memory_human: parse_redis_info_value(&info, "used_memory_human"),
        maxmemory_human: {
          let v = parse_redis_info_value(&info, "maxmemory_human");
          if v.is_empty() { "0B".to_string() } else { v }
        },
        instantaneous_input_kbps: parse_redis_info_value(&info, "instantaneous_input_kbps"),
        instantaneous_output_kbps: parse_redis_info_value(&info, "instantaneous_output_kbps"),
      },
    })
  }
}

// ========== 进程指标 ==========

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ProcessMetrics {
  pub memory: ProcessMemory,
  pub cpu: CpuMetrics,
  pub uptime: u64,
  pub handles: i32,
  pub event_loop: EventLoopMetrics,
  pub mysql_pools: std::collections::HashMap<String, MysqlPoolStats>,
  pub mysql_server: MysqlServerStats,
  pub redis: RedisProcessStats,
  pub gc: GcMetrics,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ProcessMemory {
  pub rss: u64,
  pub heap_used: u64,
  pub heap_total: u64,
  pub heap_size_limit: u64,
  pub external: u64,
  pub array_buffers: u64,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct CpuMetrics {
  pub percent: f64,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct EventLoopMetrics {
  pub mean: f64,
  pub p50: f64,
  pub p99: f64,
  pub max: f64,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct MysqlPoolStats {
  pub total: u32,
  pub free: u32,
  pub queued: u32,
  pub limit: u32,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct MysqlServerStats {
  pub threads_connected: u64,
  pub threads_running: u64,
  pub questions: u64,
  pub slow_queries: u64,
  pub innodb_row_lock_waits: u64,
  pub innodb_row_lock_time_avg: u64,
  pub aborted_connects: u64,
  pub aborted_clients: u64,
  pub buffer_pool_hit_rate: f64,
  pub tmp_disk_table_rate: f64,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct RedisProcessStats {
  pub used_memory: u64,
  pub used_memory_peak: u64,
  pub ops_per_sec: u64,
  pub blocked_clients: u64,
  pub rejected_connections: u64,
  pub fragmentation_ratio: f64,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct GcMetrics {
  pub major_count: u64,
  pub minor_count: u64,
  pub last_pause_ms: f64,
  pub max_pause_ms: f64,
  pub total_pause_ms: f64,
}

// CPU 百分比计算：缓存上次读数
use std::sync::Mutex;
use std::time::Instant;
static CPU_PREV: Mutex<Option<(u64, Instant)>> = Mutex::new(None);

fn read_proc_cpu_ticks() -> u64 {
  // /proc/self/stat: field 14 (utime) + field 15 (stime)
  let Ok(stat) = std::fs::read_to_string("/proc/self/stat") else { return 0 };
  let fields: Vec<&str> = stat.split_whitespace().collect();
  if fields.len() < 15 { return 0; }
  let utime: u64 = fields[13].parse().unwrap_or(0);
  let stime: u64 = fields[14].parse().unwrap_or(0);
  utime + stime
}

fn get_ticks_per_sec() -> f64 {
  // 从 /proc/self/auxv 读取 AT_CLKTCK (tag=17)
  use std::sync::OnceLock;
  static CLK_TCK: OnceLock<f64> = OnceLock::new();
  *CLK_TCK.get_or_init(|| {
    if let Ok(data) = std::fs::read("/proc/self/auxv") {
      let word_size = std::mem::size_of::<usize>();
      let entry_size = word_size * 2;
      let mut offset = 0;
      while offset + entry_size <= data.len() {
        let tag = if word_size == 8 {
          u64::from_ne_bytes(data[offset..offset + 8].try_into().unwrap_or([0; 8])) as usize
        } else {
          u32::from_ne_bytes(data[offset..offset + 4].try_into().unwrap_or([0; 4])) as usize
        };
        let val = if word_size == 8 {
          u64::from_ne_bytes(data[offset + 8..offset + 16].try_into().unwrap_or([0; 8])) as f64
        } else {
          u32::from_ne_bytes(data[offset + 4..offset + 8].try_into().unwrap_or([0; 4])) as f64
        };
        if tag == 17 { return val; } // AT_CLKTCK = 17
        if tag == 0 { break; } // AT_NULL
        offset += entry_size;
      }
    }
    100.0 // 回退默认值
  })
}

fn get_cpu_percent() -> f64 {
  let ticks_per_sec = get_ticks_per_sec();

  let now = Instant::now();
  let current_ticks = read_proc_cpu_ticks();

  let mut prev = CPU_PREV.lock().unwrap();
  let percent = if let Some((prev_ticks, prev_time)) = prev.as_ref() {
    let elapsed = now.duration_since(*prev_time).as_secs_f64();
    if elapsed > 0.0 {
      let delta_ticks = current_ticks.saturating_sub(*prev_ticks) as f64;
      let cpu_seconds = delta_ticks / ticks_per_sec;
      // 对齐 NestJS: 进程耗时/墙钟时间，不除以核数，可超 100%
      cpu_seconds / elapsed * 100.0
    } else {
      0.0
    }
  } else {
    0.0
  };
  *prev = Some((current_ticks, now));
  percent
}

fn read_proc_vm_size() -> u64 {
  let Ok(status) = std::fs::read_to_string("/proc/self/status") else { return 0 };
  for line in status.lines() {
    if line.starts_with("VmSize:") {
      let parts: Vec<&str> = line.split_whitespace().collect();
      if parts.len() >= 2 {
        return parts[1].parse::<u64>().unwrap_or(0) * 1024; // kB → bytes
      }
    }
  }
  0
}

fn read_open_fd_count() -> i32 {
  std::fs::read_dir("/proc/self/fd")
    .ok()
    .map(|entries| entries.filter_map(|entry| entry.ok()).count() as i32)
    .unwrap_or(0)
}

async fn get_mysql_server_stats(state: &AppState) -> MysqlServerStats {
  let sql = "SHOW GLOBAL STATUS WHERE Variable_name IN (\
    'Threads_connected','Threads_running','Questions','Slow_queries',\
    'Aborted_connects','Aborted_clients',\
    'Innodb_row_lock_current_waits','Innodb_row_lock_time_avg',\
    'Innodb_buffer_pool_read_requests','Innodb_buffer_pool_reads',\
    'Created_tmp_disk_tables','Created_tmp_tables')";
  let rows = state
    .db_admin
    .query_all_raw(Statement::from_string(DbBackend::MySql, sql))
    .await
    .unwrap_or_default();

  let mut map = std::collections::HashMap::new();
  for row in &rows {
    let name = row.try_get::<String>("", "Variable_name").unwrap_or_default();
    let val = row.try_get::<String>("", "Value").unwrap_or_default();
    map.insert(name, val.parse::<u64>().unwrap_or(0));
  }

  let bp_reads = *map.get("Innodb_buffer_pool_reads").unwrap_or(&0);
  let bp_requests = *map.get("Innodb_buffer_pool_read_requests").unwrap_or(&0);
  let buffer_pool_hit_rate = if bp_requests > 0 {
    ((bp_requests - bp_reads) as f64 / bp_requests as f64 * 100.0 * 100.0).round() / 100.0
  } else { 100.0 };

  let tmp_disk = *map.get("Created_tmp_disk_tables").unwrap_or(&0);
  let tmp_total = *map.get("Created_tmp_tables").unwrap_or(&0);
  let tmp_disk_table_rate = if tmp_total > 0 {
    (tmp_disk as f64 / tmp_total as f64 * 100.0 * 100.0).round() / 100.0
  } else { 0.0 };

  MysqlServerStats {
    threads_connected: *map.get("Threads_connected").unwrap_or(&0),
    threads_running: *map.get("Threads_running").unwrap_or(&0),
    questions: *map.get("Questions").unwrap_or(&0),
    slow_queries: *map.get("Slow_queries").unwrap_or(&0),
    innodb_row_lock_waits: *map.get("Innodb_row_lock_current_waits").unwrap_or(&0),
    innodb_row_lock_time_avg: *map.get("Innodb_row_lock_time_avg").unwrap_or(&0),
    aborted_connects: *map.get("Aborted_connects").unwrap_or(&0),
    aborted_clients: *map.get("Aborted_clients").unwrap_or(&0),
    buffer_pool_hit_rate,
    tmp_disk_table_rate,
  }
}

async fn get_redis_process_stats(state: &AppState) -> RedisProcessStats {
  let info: String = state.redis.info(Some(InfoKind::All)).await.unwrap_or_default();

  let parse = |key: &str| -> u64 {
    parse_redis_info_value(&info, key).parse().unwrap_or(0)
  };
  let parse_f64 = |key: &str| -> f64 {
    parse_redis_info_value(&info, key).parse().unwrap_or(0.0)
  };

  RedisProcessStats {
    used_memory: parse("used_memory"),
    used_memory_peak: parse("used_memory_peak"),
    ops_per_sec: parse("instantaneous_ops_per_sec"),
    blocked_clients: parse("blocked_clients"),
    rejected_connections: parse("rejected_connections"),
    fragmentation_ratio: parse_f64("mem_fragmentation_ratio"),
  }
}

fn get_mysql_pool_stats(state: &AppState) -> std::collections::HashMap<String, MysqlPoolStats> {
  let mut pools = std::collections::HashMap::new();

  let ep = &state.effective_pool_sizes;
  let pool_configs = [
    ("default", &state.db, ep.default),
    ("admin", &state.db_admin, ep.admin),
    ("client", &state.db_client, ep.client),
    ("cron", &state.db_cron, ep.cron),
  ];

  for (name, conn, limit) in pool_configs {
    let pool = conn.get_mysql_connection_pool();
    let (total, idle) = (pool.size(), pool.num_idle() as u32);
    pools.insert(name.to_string(), MysqlPoolStats {
      total,
      free: idle,
      queued: 0,
      limit,
    });
  }

  pools
}

impl DashboardService {
  pub async fn get_process_metrics(state: &AppState) -> ProcessMetrics {
    let pid = sysinfo::get_current_pid().ok();
    let mut rss = 0u64;
    if let Some(pid) = pid {
      match sysinfo::System::new_all() {
        Ok(mut sys) => {
          sys.refresh_all();
          if let Some(proc_info) = sys.process(pid) {
            rss = proc_info.memory();
          }
        }
        Err(error) => tracing::warn!(%error, "读取进程内存失败"),
      }
    }
    let vm_size = read_proc_vm_size();
    let cpu_percent = get_cpu_percent();

    let (mysql_server, redis_stats) = tokio::join!(
      get_mysql_server_stats(state),
      get_redis_process_stats(state),
    );

    ProcessMetrics {
      memory: ProcessMemory {
        rss,
        heap_used: rss,       // Rust 无托管堆，用 rss 近似
        heap_total: vm_size,
        heap_size_limit: vm_size,
        external: 0,
        array_buffers: 0,
      },
      cpu: CpuMetrics { percent: cpu_percent },
      uptime: crate::mon_server_handler::get_process_uptime_secs(),
      handles: read_open_fd_count(),
      event_loop: EventLoopMetrics { mean: 0.0, p50: 0.0, p99: 0.0, max: 0.0 },
      mysql_pools: get_mysql_pool_stats(state),
      mysql_server,
      redis: redis_stats,
      gc: GcMetrics {
        major_count: 0,
        minor_count: 0,
        last_pause_ms: 0.0,
        max_pause_ms: 0.0,
        total_pause_ms: 0.0,
      },
    }
  }
}
