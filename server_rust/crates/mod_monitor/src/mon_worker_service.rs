use std::collections::VecDeque;
use std::sync::Arc;
use std::time::Instant;

use fred::prelude::*;
use serde::{Deserialize, Serialize};
use tokio::sync::Mutex;
use tracing::{info, warn};

use qadmin_core::redis_keys;
use qadmin_infra::app_state::AppState;

// ========== 常量 ==========

const HEARTBEAT_TTL_MS: i64 = 30_000;
const HEARTBEAT_INTERVAL_SECS: u64 = 10;
const ZOMBIE_CLEANUP_INTERVAL_SECS: u64 = 120;
const TREND_SAMPLE_INTERVAL_SECS: u64 = 10;
const SNAPSHOT_EVERY: u32 = 3; // 每 3 次采样 (30s) 快照到 Redis
const SNAPSHOT_TTL_SECS: i64 = 60;
const MAX_SAMPLES: usize = 180; // 30 分钟 x 每 10 秒 = 180 个点

// ========== Worker ID ==========

pub fn worker_id() -> &'static str {
  qadmin_core::worker::worker_id()
}

// ========== 数据结构 ==========

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct WorkerInfo {
  pub id: String,
  pub lang: String,
  pub pid: u32,
  pub hostname: String,
  pub started_at: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct MemorySample {
  pub timestamp: i64,
  pub rss: u64,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct EventLoopSample {
  pub timestamp: i64,
  pub mean: f64,
  pub p50: f64,
  pub p99: f64,
  pub max: f64,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct MysqlPoolSample {
  pub timestamp: i64,
  pub total: u32,
  pub free: u32,
  pub pools: std::collections::HashMap<String, WorkerMysqlPool>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TrendsData {
  pub memory: Vec<MemorySample>,
  pub event_loop: Vec<EventLoopSample>,
  pub mysql_pool: Vec<MysqlPoolSample>,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct WorkerMetrics {
  pub memory: WorkerMemory,
  pub cpu: WorkerCpu,
  pub uptime: u64,
  pub handles: i32,
  pub event_loop: WorkerEventLoop,
  pub mysql: WorkerMysqlSimple,
  pub mysql_pools: std::collections::HashMap<String, WorkerMysqlPool>,
  pub mysql_server: serde_json::Value,
  pub redis: serde_json::Value,
  pub gc: WorkerGc,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct WorkerMemory {
  pub rss: u64,
  pub heap_used: u64,
  pub heap_total: u64,
  pub heap_size_limit: u64,
  pub external: u64,
  pub array_buffers: u64,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct WorkerCpu {
  pub percent: f64,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct WorkerEventLoop {
  pub mean: f64,
  pub p50: f64,
  pub p99: f64,
  pub max: f64,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct WorkerMysqlSimple {
  pub total: u32,
  pub free: u32,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct WorkerMysqlPool {
  pub total: u32,
  pub free: u32,
  pub queued: u32,
  pub limit: u32,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct WorkerGc {
  pub major_count: u64,
  pub minor_count: u64,
  pub last_pause_ms: f64,
  pub max_pause_ms: f64,
  pub total_pause_ms: f64,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct WorkerListItem {
  pub id: String,
  pub lang: String,
  pub pid: u32,
  pub hostname: String,
  pub started_at: String,
  pub has_metrics: bool,
  pub has_slots: bool,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct AllWorkerMetrics {
  pub workers: Vec<WorkerListItem>,
  pub metrics: serde_json::Value,
  pub slots: serde_json::Value,
}

// ========== Trend Sampler (进程级单例) ==========

pub struct TrendSampler {
  memory_history: Mutex<VecDeque<MemorySample>>,
  event_loop_history: Mutex<VecDeque<EventLoopSample>>,
  mysql_pool_history: Mutex<VecDeque<MysqlPoolSample>>,
  sample_count: Mutex<u32>,
}

impl TrendSampler {
  pub fn new() -> Self {
    Self {
      memory_history: Mutex::new(VecDeque::with_capacity(MAX_SAMPLES + 1)),
      event_loop_history: Mutex::new(VecDeque::with_capacity(MAX_SAMPLES + 1)),
      mysql_pool_history: Mutex::new(VecDeque::with_capacity(MAX_SAMPLES + 1)),
      sample_count: Mutex::new(0),
    }
  }

  // 采样一次进程指标
  pub async fn sample(&self, state: &AppState) {
    let redis = &state.redis;
    let now = chrono::Utc::now().timestamp_millis();
    let rss = read_rss_bytes();

    {
      let mut history = self.memory_history.lock().await;
      history.push_back(MemorySample { timestamp: now, rss });
      if history.len() > MAX_SAMPLES {
        history.pop_front();
      }
    }

    let event_loop_snapshot = state.redis.get::<Option<String>, _>(redis_keys::WORKER_LAST_EVENT_LOOP_SNAPSHOT).await.ok().flatten()
      .and_then(|value| serde_json::from_str::<serde_json::Value>(&value).ok())
      .unwrap_or_else(|| serde_json::json!({}));
    let event_loop_mean = event_loop_snapshot.get("mean").and_then(|value| value.as_i64()).unwrap_or(0) as f64;
    let event_loop_p50 = event_loop_snapshot.get("p50").and_then(|value| value.as_i64()).unwrap_or(0) as f64;
    let event_loop_p99 = event_loop_snapshot.get("p99").and_then(|value| value.as_i64()).unwrap_or(0) as f64;
    let event_loop_max = event_loop_snapshot.get("max").and_then(|value| value.as_i64()).unwrap_or(0) as f64;

    // eventLoop: 读取进程事件循环延迟快照
    {
      let mut history = self.event_loop_history.lock().await;
      history.push_back(EventLoopSample {
        timestamp: now,
        mean: event_loop_mean,
        p50: event_loop_p50,
        p99: event_loop_p99,
        max: event_loop_max,
      });
      if history.len() > MAX_SAMPLES {
        history.pop_front();
      }
    }

    // mysqlPool: 汇总 4 个池（对齐 NestJS mon_trend_sampler 的口径）
    {
      let mut total_sum: u32 = 0;
      let mut idle_sum: u32 = 0;
      let ep = &state.effective_pool_sizes;
      let pool_configs: &[(&str, &sea_orm::DatabaseConnection, u32)] = &[
        ("default", &state.db, ep.default),
        ("admin", &state.db_admin, ep.admin),
        ("client", &state.db_client, ep.client),
        ("cron", &state.db_cron, ep.cron),
      ];
      let mut pools = std::collections::HashMap::new();
      for (name, conn, limit) in pool_configs {
        let pool = conn.get_mysql_connection_pool();
        let total = pool.size();
        let free = pool.num_idle() as u32;
        total_sum += total;
        idle_sum += free;
        pools.insert((*name).to_string(), WorkerMysqlPool { total, free, queued: 0, limit: *limit });
      }
      let mut history = self.mysql_pool_history.lock().await;
      history.push_back(MysqlPoolSample {
        timestamp: now,
        total: total_sum,
        free: idle_sum,
        pools,
      });
      if history.len() > MAX_SAMPLES {
        history.pop_front();
      }
    }

    let mut count = self.sample_count.lock().await;
    *count += 1;
    if *count % SNAPSHOT_EVERY == 0 {
      // 趋势快照
      let trends = self.get_trends().await;
      let json = serde_json::to_string(&trends).unwrap_or_default();
      let wid = worker_id();
      let key = redis_keys::worker_snapshot(wid, "trends");
      let _: Result<(), _> = redis
        .set(&key, json.as_str(), Some(Expiration::EX(SNAPSHOT_TTL_SECS)), None::<SetOptions>, false)
        .await;

      // 进程指标快照（供 get_all_worker_metrics 聚合）
      let vm_size = read_vm_size_bytes();
      // 构建 mysqlPools（4 个池）
      let mut mysql_pools = std::collections::HashMap::new();
      let ep = &state.effective_pool_sizes;
      let pool_configs: &[(&str, &sea_orm::DatabaseConnection, u32)] = &[
        ("default", &state.db, ep.default),
        ("admin", &state.db_admin, ep.admin),
        ("client", &state.db_client, ep.client),
        ("cron", &state.db_cron, ep.cron),
      ];
      for (name, conn, limit) in pool_configs {
        let pool = conn.get_mysql_connection_pool();
        let (total, idle) = (pool.size(), pool.num_idle() as u32);
        mysql_pools.insert(name.to_string(), WorkerMysqlPool { total, free: idle, queued: 0, limit: *limit });
      }

      // 聚合 mysql 简单指标（所有池合计）
      let mysql_total: u32 = mysql_pools.values().map(|p| p.total).sum();
      let mysql_free: u32 = mysql_pools.values().map(|p| p.free).sum();

      let process_metrics = WorkerMetrics {
        memory: WorkerMemory { rss, heap_used: rss, heap_total: vm_size, heap_size_limit: vm_size, external: 0, array_buffers: 0 },
        cpu: WorkerCpu { percent: read_cpu_percent() },
        uptime: crate::mon_server_handler::get_process_uptime_secs(),
        handles: read_open_fd_count(),
        event_loop: WorkerEventLoop {
          mean: event_loop_mean,
          p50: event_loop_p50,
          p99: event_loop_p99,
          max: event_loop_max,
        },
        mysql: WorkerMysqlSimple { total: mysql_total, free: mysql_free },
        mysql_pools,
        mysql_server: serde_json::json!({}),
        redis: serde_json::json!({}),
        gc: WorkerGc { major_count: 0, minor_count: 0, last_pause_ms: 0.0, max_pause_ms: 0.0, total_pause_ms: 0.0 },
      };
      let process_json = serde_json::to_string(&process_metrics).unwrap_or_default();
      let process_key = redis_keys::worker_snapshot(wid, "process");
      let _: Result<(), _> = redis
        .set(&process_key, process_json.as_str(), Some(Expiration::EX(SNAPSHOT_TTL_SECS)), None::<SetOptions>, false)
        .await;
    }
  }

  pub async fn get_trends(&self) -> TrendsData {
    let memory = self.memory_history.lock().await.iter().cloned().collect();
    let event_loop = self.event_loop_history.lock().await.iter().cloned().collect();
    let mysql_pool = self.mysql_pool_history.lock().await.iter().cloned().collect();
    TrendsData {
      memory,
      event_loop,
      mysql_pool,
    }
  }
}

pub async fn current_realtime(_state: &AppState) -> serde_json::Value {
  let cpu_start = read_process_cpu_ticks();
  let timer_start = Instant::now();
  tokio::time::sleep(std::time::Duration::from_secs(1)).await;
  let elapsed_secs = timer_start.elapsed().as_secs_f64();
  let cpu_end = read_process_cpu_ticks();
  let vm_size = read_vm_size_bytes();
  let rss = read_rss_bytes();
  let cpu_percent = if elapsed_secs > 0.0 {
    let delta = cpu_end.saturating_sub(cpu_start) as f64;
    delta / read_clk_tck() / elapsed_secs * 100.0
  } else {
    0.0
  };

  serde_json::json!({
    "workerId": worker_id(),
    "pid": std::process::id(),
    "uptimeSec": crate::mon_server_handler::get_process_uptime_secs(),
    "cpuPercent": (cpu_percent * 10.0).round() / 10.0,
    "eventLoopUtilization": serde_json::Value::Null,
    "memory": {
      "rss": rss,
      "heapUsed": rss,
      "heapTotal": vm_size,
      "external": 0,
    }
  })
}

// 从 /proc/self/status 读取 RSS (字节)
fn read_rss_bytes() -> u64 {
  std::fs::read_to_string("/proc/self/status")
    .ok()
    .and_then(|s| {
      s.lines()
        .find(|l| l.starts_with("VmRSS:"))
        .and_then(|l| {
          l.split_whitespace()
            .nth(1)
            .and_then(|v| v.parse::<u64>().ok())
        })
    })
    .unwrap_or(0)
    * 1024 // kB -> bytes
}

// 从 /proc/self/status 读取 VmSize (字节)
fn read_vm_size_bytes() -> u64 {
  std::fs::read_to_string("/proc/self/status")
    .ok()
    .and_then(|s| {
      s.lines()
        .find(|l| l.starts_with("VmSize:"))
        .and_then(|l| {
          l.split_whitespace()
            .nth(1)
            .and_then(|v| v.parse::<u64>().ok())
        })
    })
    .unwrap_or(0)
    * 1024 // kB -> bytes
}

fn read_open_fd_count() -> i32 {
  std::fs::read_dir("/proc/self/fd")
    .ok()
    .map(|entries| entries.filter_map(|entry| entry.ok()).count() as i32)
    .unwrap_or(0)
}

fn read_clk_tck() -> f64 {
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
        if tag == 17 { return val; }
        if tag == 0 { break; }
        offset += entry_size;
      }
    }
    100.0
  })
}

fn read_process_cpu_ticks() -> u64 {
  let Ok(stat) = std::fs::read_to_string("/proc/self/stat") else { return 0 };
  let fields: Vec<&str> = stat.split_whitespace().collect();
  if fields.len() < 15 {
    return 0;
  }
  let utime: u64 = fields[13].parse().unwrap_or(0);
  let stime: u64 = fields[14].parse().unwrap_or(0);
  utime + stime
}

// 从 /proc/self/stat 读取 CPU ticks 并计算百分比（对齐 NestJS 口径：不除以核数）
fn read_cpu_percent() -> f64 {
  use std::sync::Mutex;
  use std::time::Instant;
  static PREV: Mutex<Option<(u64, Instant)>> = Mutex::new(None);

  let Ok(stat) = std::fs::read_to_string("/proc/self/stat") else { return 0.0 };
  let fields: Vec<&str> = stat.split_whitespace().collect();
  if fields.len() < 15 { return 0.0; }
  let utime: u64 = fields[13].parse().unwrap_or(0);
  let stime: u64 = fields[14].parse().unwrap_or(0);
  let current_ticks = utime + stime;
  let ticks_per_sec = read_clk_tck();

  let now = Instant::now();
  let mut prev = PREV.lock().unwrap();
  let percent = if let Some((prev_ticks, prev_time)) = prev.as_ref() {
    let elapsed = now.duration_since(*prev_time).as_secs_f64();
    if elapsed > 0.0 {
      let delta = current_ticks.saturating_sub(*prev_ticks) as f64;
      delta / ticks_per_sec / elapsed * 100.0
    } else {
      0.0
    }
  } else {
    0.0
  };
  *prev = Some((current_ticks, now));
  percent
}

// ========== Worker Registry 查询 ==========

pub struct WorkerRegistryService;

impl WorkerRegistryService {
  // 注册当前 worker
  pub async fn register(redis: &fred::clients::Pool) {
    let wid = worker_id();
    let info = serde_json::json!({
      "lang": "rust",
      "pid": std::process::id(),
      "hostname": qadmin_core::worker::worker_hostname(),
      "startedAt": chrono::Utc::now().to_rfc3339(),
    });
    let _: Result<(), _> = redis.hset(redis_keys::WORKERS, (wid, info.to_string().as_str())).await;
    let _: Result<(), _> = redis
      .set(&redis_keys::worker_heartbeat(wid), "1", Some(Expiration::PX(HEARTBEAT_TTL_MS)), None::<SetOptions>, false)
      .await;
    info!("Worker 注册完成: {wid}");
  }

  // 注销当前 worker
  pub async fn deregister(redis: &fred::clients::Pool) {
    let wid = worker_id();
    let _: Result<i64, _> = redis.hdel(redis_keys::WORKERS, wid).await;
    let _: Result<i64, _> = redis.del(&redis_keys::worker_heartbeat(wid)).await;
    let _: Result<i64, _> = redis.del(&redis_keys::worker_snapshot(wid, "trends")).await;
    let _: Result<i64, _> = redis.del(&redis_keys::worker_snapshot(wid, "process")).await;
    let _: Result<i64, _> = redis.del(&redis_keys::worker_snapshot(wid, "slots")).await;
    let _: Result<i64, _> = redis.del(&redis_keys::worker_snapshot(wid, "runtime")).await;
    info!("Worker 注销完成: {wid}");
  }

  // 心跳续期
  pub async fn heartbeat(redis: &fred::clients::Pool) {
    let wid = worker_id();
    let _: Result<(), _> = redis
      .set(&redis_keys::worker_heartbeat(wid), "1", Some(Expiration::PX(HEARTBEAT_TTL_MS)), None::<SetOptions>, false)
      .await;
  }

  // 获取在线 worker ID 列表
  pub async fn get_online_workers(redis: &fred::clients::Pool) -> Vec<String> {
    let all: std::collections::HashMap<String, String> = redis.hgetall(redis_keys::WORKERS).await.unwrap_or_default();
    let mut result = Vec::new();
    for wid in all.keys() {
      let exists: bool = redis.exists(&redis_keys::worker_heartbeat(wid)).await.unwrap_or(false);
      if exists {
        result.push(wid.clone());
      } else {
        // 惰性清理
        let _: Result<i64, _> = redis.hdel(redis_keys::WORKERS, wid.as_str()).await;
      }
    }
    result
  }

  // 获取 worker 列表（仅在线）
  pub async fn get_worker_list(redis: &fred::clients::Pool) -> Vec<WorkerInfo> {
    let all: std::collections::HashMap<String, String> = redis.hgetall(redis_keys::WORKERS).await.unwrap_or_default();
    let online = Self::get_online_workers(redis).await;
    let online_set: std::collections::HashSet<&String> = online.iter().collect();
    let mut result = Vec::new();
    for (wid, json) in &all {
      if !online_set.contains(wid) {
        continue;
      }
      if let Ok(info) = serde_json::from_str::<serde_json::Value>(json) {
        result.push(WorkerInfo {
          id: wid.clone(),
          lang: info["lang"].as_str().unwrap_or("unknown").to_string(),
          pid: info["pid"].as_u64().unwrap_or(0) as u32,
          hostname: info["hostname"].as_str().unwrap_or("unknown").to_string(),
          started_at: info["startedAt"].as_str().unwrap_or("").to_string(),
        });
      }
    }
    result
  }

  // 聚合所有 worker 指标
  pub async fn get_all_worker_metrics(redis: &fred::clients::Pool) -> AllWorkerMetrics {
    let workers_raw = Self::get_worker_list(redis).await;
    if workers_raw.is_empty() {
      return AllWorkerMetrics {
        workers: vec![],
        metrics: serde_json::json!({}),
        slots: serde_json::json!({}),
      };
    }

    let mut metrics = serde_json::Map::new();
    let mut slots = serde_json::Map::new();
    let mut workers = Vec::new();

    for worker in &workers_raw {
      let process_json: Option<String> = redis
        .get(&redis_keys::worker_snapshot(&worker.id, "process"))
        .await
        .unwrap_or(None);
      let slots_json: Option<String> = redis
        .get(&redis_keys::worker_snapshot(&worker.id, "slots"))
        .await
        .unwrap_or(None);

      let has_metrics = process_json.is_some();
      let has_slots = slots_json.is_some();

      if let Some(ref pj) = process_json {
        if let Ok(v) = serde_json::from_str::<serde_json::Value>(pj) {
          metrics.insert(worker.id.clone(), v);
        }
      }

      if let Some(ref sj) = slots_json {
        if let Ok(data) = serde_json::from_str::<serde_json::Value>(sj) {
          let mut total_concurrent = 0i64;
          let mut total_waiting = 0i64;
          if let Some(slot_arr) = data["slots"].as_array() {
            for slot in slot_arr {
              total_concurrent += slot["c"].as_i64().unwrap_or(0);
            }
          }
          if let Some(wait_arr) = data["waiting"].as_array() {
            for wait in wait_arr {
              total_waiting += wait["w"].as_i64().unwrap_or(0);
            }
          }
          slots.insert(
            worker.id.clone(),
            serde_json::json!({ "totalConcurrent": total_concurrent, "totalWaiting": total_waiting }),
          );
        }
      } else {
        slots.insert(
          worker.id.clone(),
          serde_json::json!({ "totalConcurrent": 0, "totalWaiting": 0 }),
        );
      }

      workers.push(WorkerListItem {
        id: worker.id.clone(),
        lang: worker.lang.clone(),
        pid: worker.pid,
        hostname: worker.hostname.clone(),
        started_at: worker.started_at.clone(),
        has_metrics,
        has_slots,
      });
    }

    AllWorkerMetrics {
      workers,
      metrics: serde_json::Value::Object(metrics),
      slots: serde_json::Value::Object(slots),
    }
  }

  // 从 Redis 读取指定 worker 列表的趋势快照
  pub async fn get_remote_trends(
    redis: &fred::clients::Pool,
    worker_ids: &[String],
  ) -> std::collections::HashMap<String, TrendsData> {
    let mut result = std::collections::HashMap::new();
    for wid in worker_ids {
      let json: Option<String> = redis.get(&redis_keys::worker_snapshot(wid, "trends")).await.unwrap_or(None);
      if let Some(ref j) = json {
        if let Ok(trends) = serde_json::from_str::<TrendsData>(j) {
          result.insert(wid.clone(), trends);
        }
      }
    }
    result
  }

  // 清理 zombie workers
  pub async fn cleanup_zombies(redis: &fred::clients::Pool) {
    let all: std::collections::HashMap<String, String> = redis.hgetall(redis_keys::WORKERS).await.unwrap_or_default();
    let current_wid = worker_id();
    let mut cleaned = 0;

    for wid in all.keys() {
      if *wid == current_wid {
        continue;
      }
      let exists: bool = redis.exists(&redis_keys::worker_heartbeat(wid)).await.unwrap_or(true);
      if !exists {
        let _: Result<i64, _> = redis.hdel(redis_keys::WORKERS, wid.as_str()).await;
        // 清理快照
        let _: Result<i64, _> = redis.del(&redis_keys::worker_snapshot(wid, "trends")).await;
        let _: Result<i64, _> = redis.del(&redis_keys::worker_snapshot(wid, "process")).await;
        let _: Result<i64, _> = redis.del(&redis_keys::worker_snapshot(wid, "slots")).await;
        cleaned += 1;
      }
    }

    if cleaned > 0 {
      warn!("清理 {} 个 zombie worker", cleaned);
    }
  }
}

// ========== 后台任务启动 ==========

pub fn start_worker_background_tasks(state: AppState, trend_sampler: Arc<TrendSampler>) {
  let redis = state.redis.clone();
  let redis2 = state.redis.clone();
  let state3 = state.clone();

  // 心跳循环 (每 10 秒)
  tokio::spawn(async move {
    let mut interval = tokio::time::interval(std::time::Duration::from_secs(HEARTBEAT_INTERVAL_SECS));
    loop {
      interval.tick().await;
      WorkerRegistryService::heartbeat(&redis).await;
    }
  });

  // Zombie 清理循环 (每 2 分钟)
  tokio::spawn(async move {
    // 启动时先清理一次
    WorkerRegistryService::cleanup_zombies(&redis2).await;
    let mut interval = tokio::time::interval(std::time::Duration::from_secs(ZOMBIE_CLEANUP_INTERVAL_SECS));
    loop {
      interval.tick().await;
      WorkerRegistryService::cleanup_zombies(&redis2).await;
    }
  });

  // Trend 采样循环 (每 10 秒)
  tokio::spawn(async move {
    let mut interval = tokio::time::interval(std::time::Duration::from_secs(TREND_SAMPLE_INTERVAL_SECS));
    loop {
      interval.tick().await;
      trend_sampler.sample(&state3).await;
    }
  });
}
