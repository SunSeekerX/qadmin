// API 日志定时清理，对齐 NestJS api_log_cleanup.job.ts
//
// 每天 02:00（业务时区 BIZ_TIMEZONE）按保留天数删除过期访问/错误日志，防止表无限增长。
// 多实例（多后端）下抢分布式锁 qadmin:lock:cron:tracker:infra.apiLogCleanup（对齐 NestJS trackWithLock）全局只执行一次。
// 保留天数 env：API_ACCESS_LOG_RETENTION_DAYS(默认7)、API_ERROR_LOG_RETENTION_DAYS(默认30)，设 0 关闭。

use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::Duration;

use chrono::{Datelike, Duration as ChronoDuration, TimeZone, Utc};
use fred::interfaces::LuaInterface;
use fred::prelude::*;
use sea_orm::{ConnectionTrait, DbBackend, Statement};
use tracing::{debug, error, info};

use qadmin_core::redis_keys;
use qadmin_infra::app_state::AppState;

// 锁 key 由 redis_keys::cron_tracker_lock("infra.apiLogCleanup") 生成（对齐 NestJS trackWithLock）；TTL 对齐 NestJS JobLockTTL.API_LOG_CLEANUP_MS
const LOCK_TTL_MS: i64 = 300_000;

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

// 启动清理任务（main.rs 调用）
pub fn start_api_log_cleanup(state: AppState) {
  tokio::spawn(async move {
    info!("[apiLogCleanup] 清理任务已启动 (每天 02:00 业务时区)");
    loop {
      let wait = secs_until_next_run();
      tokio::time::sleep(Duration::from_secs(wait)).await;
      run_with_lock(&state).await;
      // 跑完睡 60s，避免同分钟二次触发（锁 TTL 也兜底）
      tokio::time::sleep(Duration::from_secs(60)).await;
    }
  });
}

// 距业务时区(BIZ_TIMEZONE)下一个 02:00 的秒数
// 跟随 BIZ_TIMEZONE，对齐 NestJS @Cron('0 0 2 * * *', { timeZone: env.bizTimezone }) / Go cron_fixed "0 2 * * *"
fn secs_until_next_run() -> u64 {
  let tz = qadmin_core::time_utils::biz_tz();
  let now = Utc::now();
  let now_biz = now.with_timezone(&tz);
  let mut days_ahead = 0_i64;
  let target = loop {
    let day = now_biz + ChronoDuration::days(days_ahead);
    let candidate = tz
      .with_ymd_and_hms(day.year(), day.month(), day.day(), 2, 0, 0)
      .single();
    if let Some(t) = candidate && t > now_biz {
      break t;
    }
    days_ahead += 1;
  };
  (target.with_timezone(&Utc) - now).num_seconds().max(0) as u64
}

async fn run_with_lock(state: &AppState) {
  // 跨端禁用检查：监控页禁用 infra.apiLogCleanup 时全端跳过（对齐 NestJS track 的 disabled 语义）
  if qadmin_infra::cron_tracker::is_disabled(&state.redis, "infra.apiLogCleanup").await {
    debug!("[apiLogCleanup] 跳过（监控页已禁用）");
    return;
  }
  let lock_key = redis_keys::cron_tracker_lock("infra.apiLogCleanup");
  let Some(token) = lock_try_acquire(&state.redis, &lock_key, LOCK_TTL_MS).await else {
    debug!("[apiLogCleanup] 跳过（其它实例正在执行）");
    return;
  };

  let stop = Arc::new(AtomicBool::new(false));
  {
    let stop_c = stop.clone();
    let redis_c = state.redis.clone();
    let token_c = token.clone();
    let lock_key_c = lock_key.clone();
    tokio::spawn(async move {
      let mut renew = tokio::time::interval(Duration::from_millis((LOCK_TTL_MS / 3) as u64));
      renew.tick().await;
      loop {
        renew.tick().await;
        if stop_c.load(Ordering::Relaxed) {
          break;
        }
        if !lock_renew(&redis_c, &lock_key_c, &token_c, LOCK_TTL_MS).await {
          break;
        }
      }
    });
  }

  let started = Utc::now();
  let outcome = cleanup(state).await;
  // 上报 tracker 状态：按 cleanup 真实成败记录（对齐 NestJS track 的 success/error）
  qadmin_infra::cron_tracker::record_run(&state.redis, "infra.apiLogCleanup", started, outcome.as_ref().err().map(|s| s.as_str())).await;

  stop.store(true, Ordering::Relaxed);
  lock_release(&state.redis, &lock_key, &token).await;
}

async fn cleanup(state: &AppState) -> Result<(), String> {
  let access_days = retention_days("API_ACCESS_LOG_RETENTION_DAYS", 7);
  let error_days = retention_days("API_ERROR_LOG_RETENTION_DAYS", 30);
  debug!("[apiLogCleanup] start accessDays={access_days} errorDays={error_days}");
  if access_days > 0 {
    let n = delete_before(state, "api_access_log", access_days).await?;
    info!("[apiLogCleanup] access deleted={n}");
  }
  if error_days > 0 {
    let n = delete_before(state, "api_error_log", error_days).await?;
    info!("[apiLogCleanup] error deleted={n}");
  }
  Ok(())
}

fn retention_days(key: &str, default: i64) -> i64 {
  std::env::var(key).ok().and_then(|v| v.parse::<i64>().ok()).unwrap_or(default)
}

// 分批 DELETE ... LIMIT 1000 直到删完（对齐 NestJS deleteBefore）。table 为固定字面量，无注入风险
async fn delete_before(state: &AppState, table: &str, days: i64) -> Result<u64, String> {
  let cutoff = Utc::now().naive_utc() - ChronoDuration::days(days);
  let mut total = 0u64;
  loop {
    let sql = format!("DELETE FROM {table} WHERE create_time < ? LIMIT 1000");
    let stmt = Statement::from_sql_and_values(DbBackend::MySql, sql, [cutoff.into()]);
    match state.db_cron.execute_raw(stmt).await {
      Ok(res) => {
        let affected = res.rows_affected();
        total += affected;
        if affected < 1000 {
          break;
        }
      }
      Err(e) => {
        error!("[apiLogCleanup] 删除 {table} 失败: {e}");
        return Err(format!("删除 {table} 失败: {e}"));
      }
    }
  }
  Ok(total)
}

// ===== 分布式锁原语 =====

async fn lock_try_acquire(redis: &fred::clients::Pool, key: &str, ttl_ms: i64) -> Option<String> {
  let token = format!("{:032x}", rand::random::<u128>());
  let ok: bool = redis
    .set(key, &token, Some(Expiration::PX(ttl_ms)), Some(SetOptions::NX), false)
    .await
    .unwrap_or(false);
  if ok { Some(token) } else { None }
}

async fn lock_renew(redis: &fred::clients::Pool, key: &str, token: &str, ttl_ms: i64) -> bool {
  let r: i64 = redis
    .eval(LUA_LOCK_RENEW, &[key], &[token, &ttl_ms.to_string()])
    .await
    .unwrap_or(0);
  r == 1
}

async fn lock_release(redis: &fred::clients::Pool, key: &str, token: &str) {
  let _: Result<i64, _> = redis.eval(LUA_LOCK_RELEASE, &[key], &[token]).await;
}
