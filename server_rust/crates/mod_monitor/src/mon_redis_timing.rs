// Redis 慢操作检测：对标 NestJS modules/monitor/redis_timing.hook.ts
// fred.rs 不像 ioredis 那样能覆写 sendCommand 做透明拦截，
// 这里提供 time_redis() 包装器：调用方包裹 Redis 操作，超阈值 warn 日志 + 收集到环形缓冲区

use std::sync::Mutex;
use std::sync::atomic::{AtomicI64, Ordering};

use tracing::warn;

// 慢操作阈值（ms），对标 NestJS env.redisSlowThresholdMs（默认 200）
fn slow_threshold_ms() -> i64 {
  static CACHED: AtomicI64 = AtomicI64::new(-1);
  let cached = CACHED.load(Ordering::Relaxed);
  if cached >= 0 {
    return cached;
  }
  // 未设置直接用 200（监控阈值属外部可调项，缺失给默认值，非内部配置）
  let value = std::env::var("REDIS_SLOW_THRESHOLD_MS")
    .ok()
    .and_then(|raw| raw.parse::<i64>().ok())
    .unwrap_or(200);
  CACHED.store(value, Ordering::Relaxed);
  value
}

// ========== 慢操作记录 ==========

#[derive(Clone, serde::Serialize)]
pub struct SlowRedisOp {
  pub command: String,
  pub key: String,
  pub duration_ms: u64,
  pub timestamp: i64,
}

pub struct SlowRedisCollector {
  buffer: Mutex<Vec<SlowRedisOp>>,
  pointer: Mutex<usize>,
  capacity: usize,
}

impl SlowRedisCollector {
  pub fn new(capacity: usize) -> Self {
    Self {
      buffer: Mutex::new(Vec::with_capacity(capacity)),
      pointer: Mutex::new(0),
      capacity,
    }
  }

  pub fn add(&self, entry: SlowRedisOp) {
    let mut buffer = self.buffer.lock().unwrap();
    let mut pointer = self.pointer.lock().unwrap();
    if buffer.len() < self.capacity {
      buffer.push(entry);
    } else {
      buffer[*pointer] = entry;
    }
    *pointer = (*pointer + 1) % self.capacity;
  }

  pub fn get_all(&self) -> Vec<SlowRedisOp> {
    let buffer = self.buffer.lock().unwrap();
    let pointer = self.pointer.lock().unwrap();
    if buffer.is_empty() {
      return vec![];
    }
    let mut result = if buffer.len() < self.capacity {
      buffer.clone()
    } else {
      let mut ordered = buffer[*pointer..].to_vec();
      ordered.extend_from_slice(&buffer[..*pointer]);
      ordered
    };
    result.reverse();
    result
  }

  pub fn clear(&self) {
    let mut buffer = self.buffer.lock().unwrap();
    let mut pointer = self.pointer.lock().unwrap();
    buffer.clear();
    *pointer = 0;
  }
}

// 全局单例（对齐 infra slow_query 的环形缓冲区模式）
static SLOW_REDIS_OPS: std::sync::OnceLock<SlowRedisCollector> = std::sync::OnceLock::new();

pub fn slow_redis_ops() -> &'static SlowRedisCollector {
  SLOW_REDIS_OPS.get_or_init(|| SlowRedisCollector::new(200))
}

// ========== 计时包装器 ==========

// 包装一次 Redis 操作：超阈值则 warn 日志 + 记入环形缓冲区
// command: 命令名（如 "get"/"hset"/"eval"），key: 首参（仅截断展示，不透传敏感值）
pub async fn time_redis<F, T>(command: &str, key: &str, fut: F) -> T
where
  F: std::future::Future<Output = T>,
{
  let start = std::time::Instant::now();
  let result = fut.await;
  let elapsed_ms = start.elapsed().as_millis() as i64;
  if elapsed_ms > slow_threshold_ms() {
    let key_preview = key.chars().take(80).collect::<String>();
    warn!(target: "redis::slow", "{command} {key_preview} {elapsed_ms}ms");
    slow_redis_ops().add(SlowRedisOp {
      command: command.to_string(),
      key: key_preview,
      duration_ms: elapsed_ms as u64,
      timestamp: chrono::Utc::now().timestamp_millis(),
    });
  }
  result
}
