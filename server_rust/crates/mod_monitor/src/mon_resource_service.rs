use std::collections::HashMap;

use fred::prelude::*;
use fred::interfaces::{LuaInterface, MemoryInterface};
use sea_orm::*;
use sea_orm::prelude::Decimal;
use serde::{Deserialize, Serialize};
use tracing::{debug, error, warn};

use qadmin_core::error::{AppError, AppResult};
use qadmin_core::redis_keys;
use qadmin_infra::app_state::AppState;

use crate::entities::sys_table_size_snapshot;

// ========== 常量 ==========

// 对齐共享注册表（NestJS SysRedisKeyLimits.MEM_SNAPSHOT_MAX=168，约 7 天）单一来源
const MEM_SNAPSHOT_MAX: i64 = redis_keys::MEM_SNAPSHOT_MAX as i64;

// 资源采集改为按 cron 时刻触发（每分钟 tick + cron_due_now 检查，见 start_resource_monitor），对齐 NestJS @Cron / Go cron_fixed
// 表大小保留天数
const TABLE_SIZE_RETENTION_DAYS: i64 = 30;

// 资源采集分布式 cron 锁 TTL: 120s（对标 NestJS trackWithLock(..., 120_000)）
const RESOURCE_LOCK_TTL_MS: i64 = 120_000;
// 锁 key 由 redis_keys::cron_tracker_lock(name) 在调用处生成，对齐 NestJS trackWithLock(qadmin:lock:cron:tracker:{name})，三端共享互斥

// 分布式锁原语：SET PX NX + compare-and-pexpire 续租 + compare-and-del 释放
// Lua 脚本本地复制一份，mod_monitor 不依赖其它业务 crate
const LUA_LOCK_RENEW: &str = r#"if redis.call('GET', KEYS[1]) == ARGV[1] then
  redis.call('PEXPIRE', KEYS[1], tonumber(ARGV[2]))
  return 1
end
return 0"#;

const LUA_LOCK_RELEASE: &str = r#"if redis.call('GET', KEYS[1]) == ARGV[1] then
  redis.call('DEL', KEYS[1])
  return 1
end
return 0"#;

// 获取锁：SET PX NX，拿不到返回 None
async fn lock_try_acquire(redis: &fred::clients::Pool, lock_key: &str, ttl_ms: i64) -> Option<String> {
  let token = format!("{:032x}", rand::random::<u128>());
  let ok: bool = redis
    .set(lock_key, &token, Some(Expiration::PX(ttl_ms)), Some(SetOptions::NX), false)
    .await
    .unwrap_or(false);
  if ok { Some(token) } else { None }
}

// 续租：compare-and-pexpire
async fn lock_renew(redis: &fred::clients::Pool, lock_key: &str, token: &str, ttl_ms: i64) -> bool {
  let result: i64 = redis.eval(LUA_LOCK_RENEW, &[lock_key], &[token, &ttl_ms.to_string()]).await.unwrap_or(0);
  result == 1
}

// 释放：compare-and-del
async fn lock_release(redis: &fred::clients::Pool, lock_key: &str, token: &str) {
  let _: Result<i64, _> = redis.eval(LUA_LOCK_RELEASE, &[lock_key], &[token]).await;
}

// 抢锁执行：拿到锁则跑 fut（带续租），跑完释放；拿不到锁静默跳过（其他 worker 正在执行）
// 对标 NestJS trackWithLock：多 worker/多后端只允许一个进程采集，避免重复写快照
async fn run_with_lock<F>(redis: &fred::clients::Pool, name: &str, fut: F)
where
  F: std::future::Future<Output = Result<(), String>>,
{
  // 跨端禁用检查：监控页禁用时全端跳过（对齐 NestJS track 的 disabled 语义）
  if qadmin_infra::cron_tracker::is_disabled(redis, name).await {
    debug!("资源采集跳过（监控页已禁用）: {name}");
    return;
  }
  let lock_key = redis_keys::cron_tracker_lock(name);
  let Some(token) = lock_try_acquire(redis, &lock_key, RESOURCE_LOCK_TTL_MS).await else {
    debug!("资源采集跳过（分布式锁被占用）: {lock_key}");
    return;
  };

  // 续租定时器：TTL/3 一次 compare-and-pexpire
  let stop = std::sync::Arc::new(std::sync::atomic::AtomicBool::new(false));
  {
    let stop_c = stop.clone();
    let redis_c = redis.clone();
    let token_c = token.clone();
    let key_c = lock_key.clone();
    tokio::spawn(async move {
      let mut renew = tokio::time::interval(std::time::Duration::from_millis((RESOURCE_LOCK_TTL_MS / 3) as u64));
      renew.tick().await;
      loop {
        renew.tick().await;
        if stop_c.load(std::sync::atomic::Ordering::Relaxed) { break; }
        if !lock_renew(&redis_c, &key_c, &token_c, RESOURCE_LOCK_TTL_MS).await {
          error!("资源采集锁续租失败: {key_c}");
          break;
        }
      }
    });
  }

  let started = chrono::Utc::now();
  let outcome = fut.await;
  // 上报 tracker 状态：按采集函数真实成败记录（对齐 NestJS track 的 success/error）
  qadmin_infra::cron_tracker::record_run(redis, name, started, outcome.as_ref().err().map(|s| s.as_str())).await;

  stop.store(true, std::sync::atomic::Ordering::Relaxed);
  lock_release(redis, &lock_key, &token).await;
}

// ========== 数据结构 ==========

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TableSizeSnapshot {
  pub id: i32,
  pub snapshot_at: String,
  pub table_name: String,
  pub table_rows: String,
  pub data_size_mb: String,
  pub index_size_mb: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct RedisMemorySnapshot {
  pub snapshot_at: String,
  pub total_keys: u64,
  pub used_memory: i64,
  pub used_memory_human: String,
  pub sampled_keys: usize,
  pub top_keys: Vec<RedisKeyInfo>,
  pub prefix_stats: Vec<PrefixStat>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct RedisKeyInfo {
  pub key: String,
  pub bytes: i64,
  #[serde(rename = "type")]
  pub key_type: String,
  pub ttl: i64,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PrefixStat {
  pub prefix: String,
  pub count: usize,
  pub total_bytes: i64,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct RedisMemorySummary {
  pub snapshot_at: String,
  pub total_keys: u64,
  pub used_memory: i64,
  pub used_memory_human: String,
  pub sampled_keys: usize,
}

// ========== Service ==========

pub struct ResourceMonitorService;

impl ResourceMonitorService {
  // ========== 表大小采集 ==========

  pub async fn collect_table_sizes(state: &AppState) -> Result<(), String> {
    let rows = match state
      .db_cron
      .query_all_raw(Statement::from_string(
        DbBackend::MySql,
        "SHOW TABLE STATUS".to_string(),
      ))
      .await
    {
      Ok(r) => r,
      Err(e) => {
        warn!("SHOW TABLE STATUS 失败: {e}");
        return Err(format!("SHOW TABLE STATUS 失败: {e}"));
      }
    };

    let now = chrono::Utc::now().naive_utc();
    let mut snapshots = Vec::with_capacity(rows.len());
    let mut last_err: Option<String> = None;

    for row in &rows {
      let name: String = row.try_get("", "Name").unwrap_or_default();
      let data_length: i64 = row.try_get("", "Data_length").unwrap_or(0);
      let index_length: i64 = row.try_get("", "Index_length").unwrap_or(0);
      let table_rows: i64 = row.try_get("", "Rows").unwrap_or(0);

      let data_size_mb = data_length as f64 / 1024.0 / 1024.0;
      let index_size_mb = index_length as f64 / 1024.0 / 1024.0;

      snapshots.push(sys_table_size_snapshot::ActiveModel {
        id: NotSet,
        snapshot_at: Set(now),
        table_name: Set(name),
        table_rows: Set(table_rows.to_string()),
        data_size_mb: Set(Decimal::from_f64_retain(data_size_mb)
          .unwrap_or(Decimal::ZERO)
          .round_dp(2)),
        index_size_mb: Set(Decimal::from_f64_retain(index_size_mb)
          .unwrap_or(Decimal::ZERO)
          .round_dp(2)),
      });
    }

    if !snapshots.is_empty() {
      if let Err(e) = sys_table_size_snapshot::Entity::insert_many(snapshots)
        .exec(&state.db_cron)
        .await
      {
        warn!("插入表大小快照失败: {e}");
        last_err = Some(format!("插入表大小快照失败: {e}"));
      }
    }

    // 清理旧数据
    let cutoff = now - chrono::Duration::days(TABLE_SIZE_RETENTION_DAYS);
    let delete_sql = format!(
      "DELETE FROM sys_table_size_snapshot WHERE snapshot_at < '{}'",
      cutoff.format("%Y-%m-%d %H:%M:%S")
    );
    if let Err(e) = state
      .db_cron
      .execute_raw(Statement::from_string(DbBackend::MySql, delete_sql))
      .await
    {
      warn!("清理过期表大小快照失败: {e}");
      last_err = Some(format!("清理过期表大小快照失败: {e}"));
    }

    debug!("采集 {} 张表大小", rows.len());
    match last_err {
      Some(e) => Err(e),
      None => Ok(()),
    }
  }

  // 获取最新快照
  pub async fn get_latest_table_sizes(state: &AppState) -> AppResult<Vec<TableSizeSnapshot>> {
    // 查最新的 snapshot_at
    let latest = state
      .db_admin
      .query_one_raw(Statement::from_string(
        DbBackend::MySql,
        "SELECT MAX(snapshot_at) as max_at FROM sys_table_size_snapshot".to_string(),
      ))
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;

    let max_at: Option<chrono::NaiveDateTime> = latest
      .and_then(|r| r.try_get::<Option<chrono::NaiveDateTime>>("", "max_at").ok())
      .flatten();

    let max_at = match max_at {
      Some(v) => v,
      None => return Ok(vec![]),
    };

    let sql = format!(
      "SELECT id, snapshot_at, table_name, table_rows, data_size_mb, index_size_mb \
       FROM sys_table_size_snapshot \
       WHERE snapshot_at = '{}' \
       ORDER BY data_size_mb DESC",
      max_at.format("%Y-%m-%d %H:%M:%S")
    );

    let rows = state
      .db_admin
      .query_all_raw(Statement::from_string(DbBackend::MySql, sql))
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;

    let result = rows
      .iter()
      .map(|row| {
        let data_size: Decimal = row.try_get("", "data_size_mb").unwrap_or(Decimal::ZERO);
        let index_size: Decimal = row.try_get("", "index_size_mb").unwrap_or(Decimal::ZERO);
        TableSizeSnapshot {
          id: row.try_get::<i32>("", "id").unwrap_or(0),
          snapshot_at: row
            .try_get::<chrono::NaiveDateTime>("", "snapshot_at")
            .map(|t| qadmin_core::time_utils::format_biz_time(&t))
            .unwrap_or_default(),
          table_name: row.try_get::<String>("", "table_name").unwrap_or_default(),
          table_rows: row.try_get::<String>("", "table_rows").unwrap_or_else(|_| "0".to_string()),
          data_size_mb: data_size.to_string(),
          index_size_mb: index_size.to_string(),
        }
      })
      .collect();
    Ok(result)
  }

  // 获取指定表的趋势
  pub async fn get_table_size_trend(
    state: &AppState,
    table_name: &str,
    days: i32,
  ) -> AppResult<Vec<TableSizeSnapshot>> {
    let cutoff = chrono::Utc::now().naive_utc() - chrono::Duration::days(days as i64);
    let sql = format!(
      "SELECT id, snapshot_at, table_name, table_rows, data_size_mb, index_size_mb \
       FROM sys_table_size_snapshot \
       WHERE table_name = '{}' AND snapshot_at > '{}' \
       ORDER BY snapshot_at ASC",
      table_name.replace('\'', "''"),
      cutoff.format("%Y-%m-%d %H:%M:%S")
    );

    let rows = state
      .db_admin
      .query_all_raw(Statement::from_string(DbBackend::MySql, sql))
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;

    let result = rows
      .iter()
      .map(|row| {
        let data_size: Decimal = row.try_get("", "data_size_mb").unwrap_or(Decimal::ZERO);
        let index_size: Decimal = row.try_get("", "index_size_mb").unwrap_or(Decimal::ZERO);
        TableSizeSnapshot {
          id: row.try_get::<i32>("", "id").unwrap_or(0),
          snapshot_at: row
            .try_get::<chrono::NaiveDateTime>("", "snapshot_at")
            .map(|t| qadmin_core::time_utils::format_biz_time(&t))
            .unwrap_or_default(),
          table_name: row.try_get::<String>("", "table_name").unwrap_or_default(),
          table_rows: row.try_get::<String>("", "table_rows").unwrap_or_else(|_| "0".to_string()),
          data_size_mb: data_size.to_string(),
          index_size_mb: index_size.to_string(),
        }
      })
      .collect();
    Ok(result)
  }

  // ========== Redis 内存采集 ==========

  pub async fn collect_redis_memory(redis: &fred::clients::Pool) -> Result<(), String> {
    let info: String = match redis.info(Some(fred::types::InfoKind::Memory)).await {
      Ok(i) => i,
      Err(e) => {
        warn!("Redis INFO 失败: {e}");
        return Err(format!("Redis INFO 失败: {e}"));
      }
    };

    let mut last_err: Option<String> = None;
    let db_size: u64 = match redis.dbsize().await {
      Ok(n) => n,
      Err(e) => {
        warn!("Redis DBSIZE 失败: {e}");
        last_err = Some(format!("Redis DBSIZE 失败: {e}"));
        0
      }
    };

    let used_memory = parse_redis_info_value(&info, "used_memory")
      .parse::<i64>()
      .unwrap_or(0);
    let used_memory_human = parse_redis_info_value(&info, "used_memory_human");
    let used_memory_human = if used_memory_human.is_empty() {
      "0B".to_string()
    } else {
      used_memory_human
    };

    // SCAN 采样 + MEMORY USAGE
    let sample_size = 2000usize;
    let top_n = 50;
    let mut key_sizes: Vec<RedisKeyInfo> = Vec::new();
    let mut cursor = "0".to_string();
    let mut scanned = 0usize;

    loop {
      let (next_cursor, keys): (String, Vec<String>) =
        match redis.scan_page(cursor.as_str(), "*", Some(200), None).await {
          Ok(r) => r,
          Err(e) => {
            warn!("Redis SCAN 失败: {e}");
            last_err = Some(format!("Redis SCAN 失败: {e}"));
            break;
          }
        };
      cursor = next_cursor;
      if keys.is_empty() {
        if cursor == "0" {
          break;
        }
        continue;
      }

      let batch_len = keys.len().min(sample_size - scanned);
      for key in keys.iter().take(batch_len) {
        let bytes: i64 = redis.memory_usage(key.as_str(), Some(0)).await.unwrap_or(0);
        // TYPE 命令 - 使用 custom command
        let type_cmd = fred::types::CustomCommand::new("TYPE", None::<u16>, false);
        let key_type: String = fred::interfaces::ClientLike::custom::<String, _>(redis, type_cmd, vec![key.clone()])
          .await
          .unwrap_or_else(|_| "unknown".to_string());
        let ttl: i64 = redis.ttl(key.as_str()).await.unwrap_or(-1);

        key_sizes.push(RedisKeyInfo {
          key: key.clone(),
          bytes,
          key_type,
          ttl,
        });
      }

      scanned += batch_len;
      if cursor == "0" || scanned >= sample_size {
        break;
      }
    }

    // 排序取 top-N
    key_sizes.sort_by(|a, b| b.bytes.cmp(&a.bytes));
    let top_keys: Vec<RedisKeyInfo> = key_sizes.iter().take(top_n).cloned().collect();

    // 按前缀聚合
    let mut prefix_map: HashMap<String, (usize, i64)> = HashMap::new();
    for key_info in &key_sizes {
      let parts: Vec<&str> = key_info.key.splitn(3, ':').collect();
      let prefix = if parts.len() >= 2 {
        format!("{}:{}", parts[0], parts[1])
      } else {
        parts[0].to_string()
      };
      let entry = prefix_map.entry(prefix).or_insert((0, 0));
      entry.0 += 1;
      entry.1 += key_info.bytes;
    }
    let mut prefix_stats: Vec<PrefixStat> = prefix_map
      .into_iter()
      .map(|(prefix, (count, total_bytes))| PrefixStat {
        prefix,
        count,
        total_bytes,
      })
      .collect();
    prefix_stats.sort_by(|a, b| b.total_bytes.cmp(&a.total_bytes));
    prefix_stats.truncate(30);

    let snapshot = RedisMemorySnapshot {
      snapshot_at: chrono::Utc::now().to_rfc3339(),
      total_keys: db_size,
      used_memory,
      used_memory_human,
      sampled_keys: scanned,
      top_keys,
      prefix_stats,
    };

    debug!(
      "Redis 采样 {} key, top1: {} ({} bytes)",
      scanned,
      snapshot.top_keys.first().map(|k| k.key.as_str()).unwrap_or("-"),
      snapshot.top_keys.first().map(|k| k.bytes).unwrap_or(0),
    );

    // 结构性采集失败时不要把残缺快照写成“最新数据”
    if let Some(e) = last_err {
      return Err(e);
    }

    // 写入 Redis List
    let snapshot_json = serde_json::to_string(&snapshot).unwrap_or_default();
    let pushed: Result<i64, _> = redis.lpush(redis_keys::SYS_MEM_SNAPSHOT, snapshot_json.as_str()).await;
    if let Err(e) = pushed {
      warn!("写入 Redis 内存快照失败: {e}");
      return Err(format!("写入 Redis 内存快照失败: {e}"));
    }
    let trimmed: Result<(), _> = redis.ltrim(redis_keys::SYS_MEM_SNAPSHOT, 0, MEM_SNAPSHOT_MAX - 1).await;
    if let Err(e) = trimmed {
      warn!("Redis LTRIM 内存快照失败: {e}");
      return Err(format!("Redis LTRIM 内存快照失败: {e}"));
    }
    Ok(())
  }

  // 获取最新 Redis 内存快照
  pub async fn get_latest_redis_memory(
    redis: &fred::clients::Pool,
  ) -> AppResult<Option<serde_json::Value>> {
    let raw: Option<String> = redis.lindex(redis_keys::SYS_MEM_SNAPSHOT, 0).await.unwrap_or(None);
    Ok(raw.and_then(|s| serde_json::from_str(&s).ok()))
  }

  // 获取 Redis 内存历史（仅汇总）
  pub async fn get_redis_memory_history(
    redis: &fred::clients::Pool,
    limit: i32,
  ) -> AppResult<Vec<RedisMemorySummary>> {
    let items: Vec<String> = redis
      .lrange(redis_keys::SYS_MEM_SNAPSHOT, 0, (limit - 1) as i64)
      .await
      .unwrap_or_default();

    let result = items
      .iter()
      .filter_map(|s| {
        serde_json::from_str::<serde_json::Value>(s).ok().map(|d| RedisMemorySummary {
          snapshot_at: d["snapshotAt"].as_str().unwrap_or("").to_string(),
          total_keys: d["totalKeys"].as_u64().unwrap_or(0),
          used_memory: d["usedMemory"].as_i64().unwrap_or(0),
          used_memory_human: d["usedMemoryHuman"].as_str().unwrap_or("0B").to_string(),
          sampled_keys: d["sampledKeys"].as_u64().unwrap_or(0) as usize,
        })
      })
      .collect();
    Ok(result)
  }
}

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

// ========== 后台任务启动 ==========

pub fn start_resource_background_tasks(state: AppState) {
  let state_table = state.clone();
  let redis_mem = state.redis.clone();

  // 表大小采集 (每 6 小时，分布式锁抢锁执行)
  tokio::spawn(async move {
    // 对齐分钟边界后每 60s tick 检查 cron 是否到点（对齐 NestJS @Cron('0 15 */6 * * *', biz tz) / Go cron_fixed "15 */6 * * *"）
    let wait = (60 - chrono::Utc::now().timestamp().rem_euclid(60)).rem_euclid(60) as u64;
    let start = tokio::time::Instant::now() + std::time::Duration::from_secs(wait);
    let mut interval = tokio::time::interval_at(start, std::time::Duration::from_secs(60));
    loop {
      interval.tick().await;
      if state_table.config.app.disable_cron {
        continue;
      }
      if !crate::mon_job_scheduler::cron_due_now("15 */6 * * *") {
        continue;
      }
      run_with_lock(&state_table.redis, "resource.collectTableSizes", ResourceMonitorService::collect_table_sizes(&state_table)).await;
    }
  });

  // Redis 内存采集 (每 30 分钟，分布式锁抢锁执行)
  tokio::spawn(async move {
    // 对齐分钟边界后每 60s tick 检查 cron 是否到点（对齐 NestJS @Cron('0 30 * * * *', biz tz) / Go cron_fixed "30 * * * *"）
    let wait = (60 - chrono::Utc::now().timestamp().rem_euclid(60)).rem_euclid(60) as u64;
    let start = tokio::time::Instant::now() + std::time::Duration::from_secs(wait);
    let mut interval = tokio::time::interval_at(start, std::time::Duration::from_secs(60));
    loop {
      interval.tick().await;
      if state.config.app.disable_cron {
        continue;
      }
      if !crate::mon_job_scheduler::cron_due_now("30 * * * *") {
        continue;
      }
      run_with_lock(&state.redis, "resource.collectRedisMemory", ResourceMonitorService::collect_redis_memory(&redis_mem)).await;
    }
  });
}
