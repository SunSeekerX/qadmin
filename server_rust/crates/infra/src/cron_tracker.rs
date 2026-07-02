// 跨后端 cron 任务追踪协议（对齐 NestJS MonCronTrackerService.track）
// 多后端共享 qadmin:cron:disabled / last_runs / failures，使监控页「禁用任务」、任务历史、失败计数跨端一致

use fred::prelude::*;
use tracing::error;

use qadmin_core::redis_keys;

// 任务是否被监控页禁用（跨后端共享 set；对齐 NestJS isDisabled 的 sismember 部分，warmup 是 NestJS 本地启动宽限不跨端）
pub async fn is_disabled(redis: &fred::clients::Pool, name: &str) -> bool {
  // fail-closed：Redis 读失败按"禁用"处理、跳过本次（对齐 NestJS：sismember 抛错则任务不执行），避免抖动绕过监控页禁用
  match redis.sismember::<bool, _, _>(redis_keys::CRON_TRACKER_DISABLED, name).await {
    Ok(d) => d,
    Err(e) => {
      error!("cron tracker disabled 读取失败 name={name}: {e}（按禁用跳过本次）");
      true
    }
  }
}

// 记录一次执行结果到共享 tracker 状态（对齐 NestJS track 的 lastRuns/failures 语义）
// started: 任务开始的 UTC 时刻；err: None=成功，Some(msg)=失败
pub async fn record_run(redis: &fred::clients::Pool, name: &str, started: chrono::DateTime<chrono::Utc>, err: Option<&str>) {
  let duration_ms = (chrono::Utc::now() - started).num_milliseconds();
  let at = started.to_rfc3339_opts(chrono::SecondsFormat::Millis, true);
  // 形状对齐 NestJS LastRun：{at,durationMs,success,error?}（成功时不含 error 字段）
  let last_run = match err {
    Some(e) => serde_json::json!({ "at": at, "durationMs": duration_ms, "success": false, "error": e }),
    None => serde_json::json!({ "at": at, "durationMs": duration_ms, "success": true }),
  };
  let json = last_run.to_string();
  // 任务本身已执行；tracker 状态写 Redis 失败不算任务失败，但必须记录日志（否则控制面静默丢状态）
  if let Err(e) = redis.hset::<(), _, _>(redis_keys::CRON_TRACKER_LAST_RUNS, (name, json.as_str())).await {
    error!("cron tracker last_runs 写入失败 name={name}: {e}");
  }
  let fail_res: Result<(), fred::error::Error> = if err.is_none() {
    redis.hset::<(), _, _>(redis_keys::CRON_TRACKER_FAILURES, (name, "0")).await
  } else {
    redis.hincrby::<i64, _, _>(redis_keys::CRON_TRACKER_FAILURES, name, 1).await.map(|_| ())
  };
  if let Err(e) = fail_res {
    error!("cron tracker failures 写入失败 name={name}: {e}");
  }
}
