// 通用 sys_job 定时任务调度器，对齐 NestJS mon_job.service.ts
//
// 模型：每 60s tick 一次；对每个启用任务计算到点的 minute bucket，
// 抢分布式锁 qadmin:lock:cron:{jobId}:{bucket}（SET NX PX90s，跨后端恰好一次），
// 抢到才执行本端已注册的 handler；本端未注册该 handler 则跳过让给实现了的后端。
// lastTickMinute key 按语言分隔（:rust:），misfire 补偿独立于其它后端。
//
// 注意：cron 表达式按 NestJS 同样语义处理（去掉秒段取标准 5 段，'?'→'*'，分钟粒度，
// Asia/Shanghai 时区）。DOW 数字编码 cron crate 与 cron-parser 可能有细微差异，
// 实际任务多用 '*'，且窗口锁保证不会重复执行。

use std::collections::HashMap;
use std::future::Future;
use std::pin::Pin;
use std::str::FromStr;
use std::sync::LazyLock;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::Duration;

use chrono::{TimeZone, Utc};
use cron::Schedule;
use fred::interfaces::LuaInterface;
use fred::prelude::*;
use sea_orm::*;
use tracing::{debug, error, info};

use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::redis_keys;
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;
use qadmin_mod_base_tenant::tenant_context;
use qadmin_mod_base_tenant::tenant_service::TenantService;

use crate::entities::{monitor_job, monitor_job_log};

// ========== handler 注册表 ==========

type JobFut = Pin<Box<dyn Future<Output = AppResult<()>> + Send>>;
type JobHandler = fn(AppState) -> JobFut;

// 各后端各自实现同名 handler（invoke_target 即 key），未注册的 handler 本端跳过
static HANDLERS: LazyLock<HashMap<&'static str, JobHandler>> = LazyLock::new(|| {
  let mut m: HashMap<&'static str, JobHandler> = HashMap::new();
  m.insert("demo", demo_handler);
  m
});

// 内置 demo handler（移植 NestJS JobService demo，纯演示无副作用）
fn demo_handler(_state: AppState) -> JobFut {
  Box::pin(async move {
    info!("[cron] demo 定时任务执行");
    tokio::time::sleep(Duration::from_secs(10)).await;
    Ok(())
  })
}

// 校验 invoke_target 是否为本端已注册的 handler（add/update 保存时校验）
pub fn is_registered(target: &str) -> bool {
  HANDLERS.contains_key(target)
}

// ========== 常量 ==========

const WINDOW_LOCK_TTL_MS: i64 = 90_000;
const RUN_LOCK_TTL_MS: i64 = 3_600_000;

// ========== 分布式锁原语（按本仓库 per-crate 内联风格，复制自 mon_resource_service） ==========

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

// SET NX PX，拿不到返回 None（窗口锁不释放，靠 TTL 过期，对齐 NestJS tryAcquire）
async fn lock_try_acquire(redis: &fred::clients::Pool, lock_key: &str, ttl_ms: i64) -> Option<String> {
  let token = format!("{:032x}", rand::random::<u128>());
  let ok: bool = redis
    .set(lock_key, &token, Some(Expiration::PX(ttl_ms)), Some(SetOptions::NX), false)
    .await
    .unwrap_or(false);
  if ok { Some(token) } else { None }
}

async fn lock_renew(redis: &fred::clients::Pool, lock_key: &str, token: &str, ttl_ms: i64) -> bool {
  let result: i64 = redis
    .eval(LUA_LOCK_RENEW, &[lock_key], &[token, &ttl_ms.to_string()])
    .await
    .unwrap_or(0);
  result == 1
}

async fn lock_release(redis: &fred::clients::Pool, lock_key: &str, token: &str) {
  let _: Result<i64, _> = redis.eval(LUA_LOCK_RELEASE, &[lock_key], &[token]).await;
}

// 抢运行锁执行（禁止并发用）：拿到则跑 fut（带续租）返回 Some(输出)，拿不到返回 None（其它实例正在跑）
async fn with_run_lock<F, T>(redis: &fred::clients::Pool, lock_key: &str, fut: F) -> Option<T>
where
  F: Future<Output = T>,
{
  let token = lock_try_acquire(redis, lock_key, RUN_LOCK_TTL_MS).await?;

  let stop = Arc::new(AtomicBool::new(false));
  {
    let stop_c = stop.clone();
    let redis_c = redis.clone();
    let token_c = token.clone();
    let key_c = lock_key.to_string();
    tokio::spawn(async move {
      let mut renew = tokio::time::interval(Duration::from_millis((RUN_LOCK_TTL_MS / 3) as u64));
      renew.tick().await;
      loop {
        renew.tick().await;
        if stop_c.load(Ordering::Relaxed) {
          break;
        }
        if !lock_renew(&redis_c, &key_c, &token_c, RUN_LOCK_TTL_MS).await {
          error!("[cron] 运行锁续租失败: {key_c}");
          break;
        }
      }
    });
  }

  let out = fut.await;

  stop.store(true, Ordering::Relaxed);
  lock_release(redis, lock_key, &token).await;
  Some(out)
}

// ========== 调度循环 ==========

// 启动调度器（main.rs 调用），首次 tick 延后 60s（对齐 NestJS setInterval 语义）
pub fn start_job_scheduler(state: AppState) {
  tokio::spawn(async move {
    let start = tokio::time::Instant::now() + Duration::from_secs(60);
    let mut ticker = tokio::time::interval_at(start, Duration::from_secs(60));
    info!("[cron] sys_job 调度器已启动 (60s tick)");
    loop {
      ticker.tick().await;
      if let Err(e) = tick(&state).await {
        error!("[cron] tick 失败: {e}");
      }
    }
  });
}

async fn tick(state: &AppState) -> AppResult<()> {
  let now_ms = Utc::now().timestamp_millis();
  let current_minute = now_ms / 60_000;

  let jobs = monitor_job::Entity::find()
    .filter(monitor_job::Column::Status.eq("0"))
    .all(&state.db_cron)
    .await
    .db_err()?;

  for job in jobs {
    let Some(ref cron_expr) = job.cron_expression else {
      continue;
    };
    let Some(ref target) = job.invoke_target else {
      continue;
    };
    let Some(&handler) = HANDLERS.get(target.as_str()) else {
      continue; // 本端未实现该 handler，交给实现了的后端
    };
    let misfire = job.misfire_policy.clone().unwrap_or_else(|| "3".to_string());
    let buckets = due_minute_buckets(state, job.job_id, cron_expr, current_minute, &misfire).await;
    if buckets.is_empty() {
      continue;
    }
    for bucket in buckets {
      let lock_key = redis_keys::cron_window_lock(job.job_id as i32, bucket);
      if lock_try_acquire(&state.redis, &lock_key, WINDOW_LOCK_TTL_MS).await.is_some() {
        run_job(state, &job, handler).await;
      }
    }
    // 仅在本轮有到点桶时推进 lastTick（对齐 NestJS：dueBuckets 为空时 continue 不更新）
    let _: Result<(), _> = state
      .redis
      .set(
        last_tick_key(job.job_id),
        current_minute.to_string(),
        None::<Expiration>,
        None::<SetOptions>,
        false,
      )
      .await;
  }
  Ok(())
}

// 本轮应执行的 minute buckets：
// 3=放弃执行(默认)，仅当前分钟到点；2=执行一次，有漏跑仅补最近一个；1=立即执行，补齐上轮 tick 后所有漏跑窗口
async fn due_minute_buckets(
  state: &AppState,
  job_id: i64,
  expr: &str,
  current_minute: i64,
  misfire: &str,
) -> Vec<i64> {
  let Some(schedule) = parse_cron(expr) else {
    return vec![];
  };
  let current_due = is_due_at(&schedule, current_minute);

  // 仅 misfire 1/2 需要回扫漏跑窗口；3(默认)只看当前分钟，避免日级任务每 tick 回扫上千分钟
  if misfire != "1" && misfire != "2" {
    return if current_due { vec![current_minute] } else { vec![] };
  }

  let stored: Option<String> = state.redis.get(last_tick_key(job_id)).await.unwrap_or(None);
  let last_tick = stored.as_deref().and_then(|s| s.parse::<i64>().ok());
  let start_minute = match last_tick {
    Some(lt) => std::cmp::max(lt + 1, 0),
    None => current_minute,
  };
  let mut missed = Vec::new();
  let mut bucket = start_minute;
  while bucket < current_minute {
    if is_due_at(&schedule, bucket) {
      missed.push(bucket);
    }
    bucket += 1;
  }

  if misfire == "1" {
    if current_due {
      missed.push(current_minute);
    }
    missed
  } else {
    // misfire == "2"
    if let Some(&last) = missed.last() {
      vec![last]
    } else if current_due {
      vec![current_minute]
    } else {
      vec![]
    }
  }
}

// cron 归一化：Quartz 6/7 段去掉秒段取标准 5 段；'?'→'*'；秒固定 0 拼成 cron crate 的 6 段
fn parse_cron(expr: &str) -> Option<Schedule> {
  let parts: Vec<&str> = expr.split_whitespace().collect();
  let raw: &[&str] = if parts.len() >= 6 { &parts[1..6] } else { &parts[..] };
  if raw.len() != 5 {
    return None;
  }
  let five: Vec<String> = raw
    .iter()
    .map(|p| if *p == "?" { "*".to_string() } else { (*p).to_string() })
    .collect();
  let expr6 = format!("0 {}", five.join(" "));
  Schedule::from_str(&expr6).ok()
}

// 标准表达式在某 minute bucket 是否到点（按 BIZ_TIMEZONE，秒=0；biz_tz 复用 qadmin_core）
fn is_due_at(schedule: &Schedule, minute_bucket: i64) -> bool {
  let secs = minute_bucket * 60;
  let Some(dt_utc) = Utc.timestamp_opt(secs, 0).single() else {
    return false;
  };
  let dt_biz = dt_utc.with_timezone(&time_utils::biz_tz());
  schedule.includes(dt_biz)
}

// 给定 5/6 段 cron 表达式，判断"当前分钟"是否到点（按 BIZ_TIMEZONE）
// 供资源采集等 systemCron 风格任务复用（每分钟 tick 检查），对齐 Go cron_fixed 的 CronMatchesMinute
pub(crate) fn cron_due_now(expr: &str) -> bool {
  match parse_cron(expr) {
    Some(schedule) => is_due_at(&schedule, Utc::now().timestamp() / 60),
    None => false,
  }
}

fn last_tick_key(job_id: i64) -> String {
  redis_keys::cron_last_tick_minute(job_id as i32)
}

// ========== 执行 ==========

// 执行任务并记录调度日志；返回是否执行（false=禁止并发被跳过，不记录日志）
async fn run_job(state: &AppState, job: &monitor_job::Model, handler: JobHandler) -> bool {
  let tenant_mode = job.tenant_scope == "1" && tenant_context::is_enabled();

  let result: Result<(), String> = if tenant_mode {
    // 按租户遍历执行，inline await
    match TenantService::get_tenant_id_list(state).await {
      Ok(ids) => {
        let mut err = None;
        for tid in ids {
          if let Err(e) = tenant_context::run_with_tenant(tid, handler(state.clone())).await {
            err = Some(e.to_string());
            break;
          }
        }
        err.map_or(Ok(()), Err)
      }
      Err(e) => Err(e.to_string()),
    }
  } else if job.concurrent == "1" {
    // 禁止并发：抢运行锁，未抢到则跳过且不记录日志
    let run_lock_key = redis_keys::cron_run_lock(job.job_id as i32);
    let st = state.clone();
    let ran = with_run_lock(&state.redis, &run_lock_key, async move {
      tenant_context::run_ignore(handler(st)).await.map_err(|e| e.to_string())
    })
    .await;
    match ran {
      None => return false,
      Some(r) => r,
    }
  } else {
    // 允许并发：fire-and-forget，立即记“执行成功”，不等实际完成（对齐 NestJS setImmediate）
    let st = state.clone();
    let job_name = job.job_name.clone();
    tokio::spawn(async move {
      if let Err(e) = tenant_context::run_ignore(handler(st)).await {
        error!("[cron] 任务 {job_name} 执行失败: {e}");
      }
    });
    Ok(())
  };

  let (message, status, exception_info) = match result {
    Ok(()) => ("执行成功", "0", None),
    Err(e) => {
      error!("[cron] 任务 {} 执行失败: {e}", job.job_name);
      let info: String = e.chars().take(2000).collect();
      ("执行失败了", "1", Some(info))
    }
  };
  write_job_log(state, job, message, status, exception_info).await;
  true
}

async fn write_job_log(
  state: &AppState,
  job: &monitor_job::Model,
  message: &str,
  status: &str,
  exception_info: Option<String>,
) {
  let model = monitor_job_log::ActiveModel {
    job_name: Set(Some(job.job_name.clone())),
    job_group: Set(Some(job.job_group.clone())),
    invoke_target: Set(job.invoke_target.clone()),
    job_message: Set(Some(message.to_string())),
    status: Set(status.to_string()),
    exception_info: Set(Some(exception_info.unwrap_or_default())),
    create_time: Set(Some(time_utils::now_utc())),
    ..Default::default()
  };
  if let Err(e) = monitor_job_log::Entity::insert(model).exec(&state.db_cron).await {
    error!("[cron] 写任务调度日志失败: {e}");
  }
}

// 手动执行一次（用户触发，不抢窗口锁），对齐 NestJS once()
pub async fn run_once(state: &AppState, job: &monitor_job::Model) -> AppResult<()> {
  let Some(ref target) = job.invoke_target else {
    return Err(AppError::BadRequest("该任务未配置调用目标".into()));
  };
  let Some(&handler) = HANDLERS.get(target.as_str()) else {
    return Err(AppError::BadRequest(format!("该任务的 handler 未注册，无法执行: {target}")));
  };
  debug!("[cron] 手动执行任务 jobId={} target={target}", job.job_id);
  if !run_job(state, job, handler).await {
    return Err(AppError::BadRequest("任务仍在运行，已按禁止并发策略跳过".into()));
  }
  Ok(())
}
