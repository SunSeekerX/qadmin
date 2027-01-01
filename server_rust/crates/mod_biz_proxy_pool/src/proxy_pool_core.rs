// 代理池运行态核心 — 纯数据结构 + 纯函数
// 对标 NestJS: proxy_pool_core.ts
// 无 DI 依赖，可独立测试

use std::collections::{HashMap, HashSet};
use std::sync::LazyLock;

use serde::{Deserialize, Serialize};

// ========== URL 脱敏 ==========

// 脱敏代理 URL 中的凭据（protocol://user:pass@host:port -> protocol://***:***@host:port）
pub fn mask_proxy_url(raw_url: &str) -> String {
  match url::Url::parse(raw_url) {
    Ok(mut parsed) => {
      if !parsed.username().is_empty() || parsed.password().is_some() {
        let _ = parsed.set_username("***");
        let _ = parsed.set_password(Some("***"));
      }
      parsed.to_string()
    }
    Err(_) => {
      if let Some(at_pos) = raw_url.find('@') {
        if let Some(scheme_end) = raw_url.find("://") {
          if scheme_end + 3 < at_pos {
            return format!("{}***:***{}", &raw_url[..scheme_end + 3], &raw_url[at_pos..]);
          }
        }
      }
      raw_url.to_string()
    }
  }
}

// ========== 时间辅助 ==========

pub fn now_ms() -> u64 {
  std::time::SystemTime::now()
    .duration_since(std::time::UNIX_EPOCH)
    .unwrap_or_default()
    .as_millis() as u64
}

// ========== 滑动窗口 ==========

pub struct SlidingWindow {
  window_ms: u64,
  buckets: Vec<Bucket>,
  bucket_ms: u64,
  current_idx: usize,
  last_tick_ms: u64,
}

struct Bucket {
  requests: u32,
  successes: u32,
  total_latency_ms: u64,
  max_latency_ms: u64,
  timestamp_ms: u64,
}

impl Bucket {
  fn new() -> Self {
    Self { requests: 0, successes: 0, total_latency_ms: 0, max_latency_ms: 0, timestamp_ms: 0 }
  }
  fn reset(&mut self) {
    self.requests = 0;
    self.successes = 0;
    self.total_latency_ms = 0;
    self.max_latency_ms = 0;
    self.timestamp_ms = 0;
  }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct WindowStats {
  pub requests: u32,
  pub successes: u32,
  pub success_rate: f64,
  pub avg_latency_ms: u64,
  pub p99_latency_ms: u64,
}

impl SlidingWindow {
  pub fn new(window_ms: u64) -> Self {
    let bucket_ms = 1000; // 1s per bucket
    let count = (window_ms / bucket_ms) as usize;
    Self {
      window_ms,
      buckets: (0..count).map(|_| Bucket::new()).collect(),
      bucket_ms,
      current_idx: 0,
      last_tick_ms: now_ms(),
    }
  }

  fn advance(&mut self) {
    let now = now_ms();
    let elapsed = now.saturating_sub(self.last_tick_ms);
    let steps = (elapsed / self.bucket_ms) as usize;
    if steps == 0 { return; }
    self.last_tick_ms = now;
    let len = self.buckets.len();
    for _ in 0..steps.min(len) {
      self.current_idx = (self.current_idx + 1) % len;
      self.buckets[self.current_idx].reset();
    }
    self.buckets[self.current_idx].timestamp_ms = now;
  }

  pub fn record(&mut self, success: bool, latency_ms: u64) {
    self.advance();
    let b = &mut self.buckets[self.current_idx];
    b.requests += 1;
    if success { b.successes += 1; }
    b.total_latency_ms += latency_ms;
    if latency_ms > b.max_latency_ms { b.max_latency_ms = latency_ms; }
  }

  pub fn stats(&mut self) -> WindowStats {
    self.advance();
    let mut total_req = 0u32;
    let mut total_succ = 0u32;
    let mut total_lat = 0u64;
    let mut max_lat = 0u64;
    for b in &self.buckets {
      total_req += b.requests;
      total_succ += b.successes;
      total_lat += b.total_latency_ms;
      if b.max_latency_ms > max_lat { max_lat = b.max_latency_ms; }
    }
    WindowStats {
      requests: total_req,
      successes: total_succ,
      success_rate: if total_req > 0 { total_succ as f64 / total_req as f64 } else { 1.0 },
      avg_latency_ms: if total_req > 0 { total_lat / total_req as u64 } else { 0 },
      p99_latency_ms: max_lat, // 简化：用 max 近似 p99
    }
  }

  // 从 MySQL 快照回填当前 bucket
  pub fn inject_snapshot(&mut self, avg_latency_ms: u64, success_rate: f64, request_count: u32) {
    if request_count == 0 { return; }
    let successes = (request_count as f64 * success_rate).round() as u32;
    let b = &mut self.buckets[self.current_idx];
    b.requests = request_count;
    b.successes = successes;
    b.total_latency_ms = avg_latency_ms * request_count as u64;
    b.max_latency_ms = avg_latency_ms; // 近似
    b.timestamp_ms = now_ms();
    self.last_tick_ms = now_ms();
  }

  pub fn serialize(&self) -> serde_json::Value {
    let buckets: Vec<serde_json::Value> = self.buckets.iter().map(|b| {
      serde_json::json!({ "r": b.requests, "s": b.successes, "tl": b.total_latency_ms, "ml": b.max_latency_ms, "ts": b.timestamp_ms })
    }).collect();
    serde_json::json!({ "b": buckets, "bd": self.bucket_ms })
  }

  pub fn deserialize(data: &serde_json::Value, window_ms: u64) -> Self {
    let bucket_ms = data["bd"].as_u64().unwrap_or(1000);
    let count = (window_ms / bucket_ms) as usize;
    let mut buckets: Vec<Bucket> = Vec::with_capacity(count);
    if let Some(arr) = data["b"].as_array() {
      for item in arr.iter().take(count) {
        buckets.push(Bucket {
          requests: item["r"].as_u64().unwrap_or(0) as u32,
          successes: item["s"].as_u64().unwrap_or(0) as u32,
          total_latency_ms: item["tl"].as_u64().unwrap_or(0),
          max_latency_ms: item["ml"].as_u64().unwrap_or(0),
          timestamp_ms: item["ts"].as_u64().unwrap_or(0),
        });
      }
    }
    // 补齐不足的 bucket
    while buckets.len() < count {
      buckets.push(Bucket::new());
    }
    Self {
      window_ms,
      buckets,
      bucket_ms,
      current_idx: 0,
      last_tick_ms: now_ms(),
    }
  }
}

// ========== 熔断器 ==========

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub enum CircuitState {
  Closed,
  Open,
  HalfOpen,
}

pub struct CircuitBreaker {
  pub state: CircuitState,
  failure_count: u32,
  last_failure_ms: u64,
  opened_at_ms: u64,
  pub probe_in_flight: bool,
  // 配置
  failure_threshold: u32,  // 触发阈值
  failure_window_ms: u64,  // 失败窗口
  cooldown_ms: u64,        // 冷却时间
}

impl CircuitBreaker {
  pub fn new() -> Self {
    Self {
      state: CircuitState::Closed,
      failure_count: 0,
      last_failure_ms: 0,
      opened_at_ms: 0,
      probe_in_flight: false,
      failure_threshold: 5,
      failure_window_ms: 10_000,
      cooldown_ms: 30_000,
    }
  }

  pub fn record_success(&mut self) {
    if self.state == CircuitState::HalfOpen {
      self.state = CircuitState::Closed;
      self.probe_in_flight = false;
    }
    self.failure_count = 0;
  }

  pub fn record_failure(&mut self) {
    let now = now_ms();
    if now - self.last_failure_ms > self.failure_window_ms {
      self.failure_count = 0;
    }
    self.failure_count += 1;
    self.last_failure_ms = now;

    if self.state == CircuitState::HalfOpen {
      self.state = CircuitState::Open;
      self.opened_at_ms = now;
      self.probe_in_flight = false;
      return;
    }
    if self.state == CircuitState::Closed && self.failure_count >= self.failure_threshold {
      self.state = CircuitState::Open;
      self.opened_at_ms = now;
    }
  }

  // 403/429 双倍计数
  pub fn record_failure_double(&mut self) {
    self.record_failure();
    let now = now_ms();
    self.failure_count += 1;
    self.last_failure_ms = now;
    if self.state == CircuitState::Closed && self.failure_count >= self.failure_threshold {
      self.state = CircuitState::Open;
      self.opened_at_ms = now;
    }
  }

  pub fn check_half_open(&mut self) -> bool {
    if self.state == CircuitState::Open && now_ms() - self.opened_at_ms >= self.cooldown_ms {
      self.state = CircuitState::HalfOpen;
      self.probe_in_flight = false;
      return true;
    }
    false
  }

  pub fn try_acquire_probe(&mut self) -> bool {
    if self.state != CircuitState::HalfOpen { return false; }
    if self.probe_in_flight { return false; }
    self.probe_in_flight = true;
    true
  }

  pub fn serialize(&self) -> serde_json::Value {
    let state_str = match self.state {
      CircuitState::Closed => "closed",
      CircuitState::Open => "open",
      CircuitState::HalfOpen => "half_open",
    };
    serde_json::json!({ "state": state_str, "fc": self.failure_count, "lft": self.last_failure_ms, "oat": self.opened_at_ms, "pif": self.probe_in_flight })
  }

  pub fn deserialize(data: &serde_json::Value) -> Self {
    let state = match data["state"].as_str().unwrap_or("closed") {
      "open" => CircuitState::Open,
      "half_open" => CircuitState::HalfOpen,
      _ => CircuitState::Closed,
    };
    Self {
      state,
      failure_count: data["fc"].as_u64().unwrap_or(0) as u32,
      last_failure_ms: data["lft"].as_u64().unwrap_or(0),
      opened_at_ms: data["oat"].as_u64().unwrap_or(0),
      probe_in_flight: data["pif"].as_bool().unwrap_or(false),
      failure_threshold: 5,
      failure_window_ms: 10_000,
      cooldown_ms: 30_000,
    }
  }
}

// ========== 慢启动 ==========

pub struct SlowStart {
  start_time_ms: Option<u64>,
  duration_ms: u64,
  min_factor: f64,
}

impl SlowStart {
  pub fn new() -> Self {
    Self { start_time_ms: None, duration_ms: 60_000, min_factor: 0.1 }
  }

  pub fn start(&mut self) {
    self.start_time_ms = Some(now_ms());
  }

  pub fn start_time_ms(&self) -> Option<u64> {
    self.start_time_ms
  }

  pub fn set_start_time(&mut self, ms: u64) {
    self.start_time_ms = Some(ms);
  }

  pub fn get_factor(&self) -> f64 {
    match self.start_time_ms {
      None => 1.0,
      Some(start_ms) => {
        let elapsed = now_ms().saturating_sub(start_ms) as f64;
        if elapsed >= self.duration_ms as f64 { return 1.0; }
        self.min_factor + (1.0 - self.min_factor) * (elapsed / self.duration_ms as f64)
      }
    }
  }

  // 慢启动是否仍在进行中（已启动且未达满速）
  // 对标 NestJS SlowStart.isActive()，refreshRuntimeStates 据此每 5s 递增权重
  pub fn is_active(&self) -> bool {
    match self.start_time_ms {
      None => false,
      Some(start_ms) => now_ms().saturating_sub(start_ms) < self.duration_ms,
    }
  }

  pub fn serialize(&self) -> serde_json::Value {
    serde_json::json!({ "st": self.start_time_ms, "a": self.start_time_ms.is_some() })
  }

  pub fn deserialize(data: &serde_json::Value) -> Self {
    let start_time_ms = data["st"].as_u64();
    Self { start_time_ms, duration_ms: 60_000, min_factor: 0.1 }
  }
}

// ========== 代理运行时状态 ==========

pub struct ProxyRuntimeState {
  pub proxy_id: i32,
  pub context_key: String,
  pub window_1m: SlidingWindow,
  pub window_5m: SlidingWindow,
  pub window_15m: SlidingWindow,
  pub circuit_breaker: CircuitBreaker,
  pub slow_start: SlowStart,
  pub weight: i32,
  pub last_active_ms: u64,
}

impl ProxyRuntimeState {
  pub fn new(proxy_id: i32, context_key: String) -> Self {
    Self {
      proxy_id,
      context_key,
      window_1m: SlidingWindow::new(60_000),
      window_5m: SlidingWindow::new(300_000),
      window_15m: SlidingWindow::new(900_000),
      circuit_breaker: CircuitBreaker::new(),
      slow_start: SlowStart::new(),
      weight: 0,
      last_active_ms: 0,
    }
  }

  pub fn record(&mut self, success: bool, latency_ms: u64, status_code: Option<u16>) {
    self.last_active_ms = now_ms();
    self.window_1m.record(success, latency_ms);
    self.window_5m.record(success, latency_ms);
    self.window_15m.record(success, latency_ms);

    if success {
      let old_state = self.circuit_breaker.state;
      self.circuit_breaker.record_success();
      // half_open 成功 → 启动慢启动
      if old_state == CircuitState::HalfOpen && self.circuit_breaker.state == CircuitState::Closed {
        self.slow_start.start();
      }
    } else {
      match status_code {
        Some(403) | Some(429) => self.circuit_breaker.record_failure_double(),
        _ => self.circuit_breaker.record_failure(),
      }
    }
  }

  pub fn serialize(&self) -> String {
    let val = serde_json::json!({
      "w1": self.window_1m.serialize(),
      "w5": self.window_5m.serialize(),
      "w15": self.window_15m.serialize(),
      "cb": self.circuit_breaker.serialize(),
      "ss": self.slow_start.serialize(),
      "wt": self.weight,
      "la": self.last_active_ms,
    });
    val.to_string()
  }

  pub fn deserialize(proxy_id: i32, context_key: String, json_str: &str) -> Option<Self> {
    let data: serde_json::Value = serde_json::from_str(json_str).ok()?;
    Some(Self {
      proxy_id,
      context_key,
      window_1m: SlidingWindow::deserialize(&data["w1"], 60_000),
      window_5m: SlidingWindow::deserialize(&data["w5"], 300_000),
      window_15m: SlidingWindow::deserialize(&data["w15"], 900_000),
      circuit_breaker: CircuitBreaker::deserialize(&data["cb"]),
      slow_start: SlowStart::deserialize(&data["ss"]),
      weight: data["wt"].as_i64().unwrap_or(0) as i32,
      last_active_ms: data["la"].as_u64().unwrap_or(0),
    })
  }
}

// ========== 权重计算（纯函数） ==========

pub fn compute_health_factor(success_rate_1m: f64) -> f64 {
  if success_rate_1m >= 0.99 { 1.0 }
  else if success_rate_1m >= 0.95 { 0.8 }
  else if success_rate_1m >= 0.90 { 0.7 }
  else if success_rate_1m >= 0.80 { 0.5 }
  else if success_rate_1m >= 0.50 { 0.3 }
  else { 0.0 }
}

pub fn compute_latency_factor(p99_ms: u64) -> f64 {
  if p99_ms == 0 { 1.0 }
  else if p99_ms <= 200 { 1.0 }
  else if p99_ms <= 500 { 0.8 }
  else if p99_ms <= 1000 { 0.6 }
  else if p99_ms <= 3000 { 0.3 }
  else { 0.1 }
}

pub fn compute_success_rate_factor(rate_5m: f64) -> f64 {
  if rate_5m >= 0.99 { 1.0 }
  else if rate_5m >= 0.95 { 0.8 }
  else if rate_5m >= 0.90 { 0.6 }
  else if rate_5m >= 0.80 { 0.5 }
  else { 0.3 }
}

pub fn compute_dynamic_weight(base_weight: i32, state: &mut ProxyRuntimeState, aggregated: Option<&AggregatedStats>) -> i32 {
  // 熔断器检查
  if state.circuit_breaker.state == CircuitState::Open {
    state.circuit_breaker.check_half_open();
    if state.circuit_breaker.state == CircuitState::Open { return 0; }
  }

  // half_open: 极低权重允许探测
  if state.circuit_breaker.state == CircuitState::HalfOpen {
    if state.circuit_breaker.probe_in_flight { return 0; }
    return 1;
  }

  // 优先使用聚合统计（跨 shard），否则用本地窗口
  let (stats_1m_rate, stats_1m_p99, stats_5m_rate, has_data) = match aggregated {
    Some(agg) => (
      agg.success_rate_1m,
      agg.p99_latency_1m,
      agg.success_rate_5m,
      agg.requests_1m > 0 || agg.requests_5m > 0,
    ),
    None => {
      let s1 = state.window_1m.stats();
      let s5 = state.window_5m.stats();
      (s1.success_rate, s1.p99_latency_ms, s5.success_rate, s1.requests > 0 || s5.requests > 0)
    }
  };

  // 无数据时返回基础权重 * 慢启动因子
  if !has_data {
    return (base_weight as f64 * state.slow_start.get_factor()).round() as i32;
  }

  let health = compute_health_factor(stats_1m_rate);
  let latency = compute_latency_factor(stats_1m_p99);
  let success = compute_success_rate_factor(stats_5m_rate);
  let slow_start = state.slow_start.get_factor();

  let w = (base_weight as f64 * health * latency * success * slow_start).round() as i32;
  w.clamp(0, 100)
}

// ========== 聚合统计（跨 shard 聚合用） ==========

pub struct AggregatedStats {
  pub requests_1m: u32,
  pub success_rate_1m: f64,
  pub p99_latency_1m: u64,
  pub requests_5m: u32,
  pub success_rate_5m: f64,
}

pub fn aggregate_shard_stats(states: &mut [ProxyRuntimeState]) -> AggregatedStats {
  let mut req_1m = 0u32;
  let mut succ_1m = 0u32;
  let mut max_p99_1m = 0u64;
  let mut req_5m = 0u32;
  let mut succ_5m = 0u32;
  for state in states.iter_mut() {
    let s1 = state.window_1m.stats();
    let s5 = state.window_5m.stats();
    req_1m += s1.requests;
    succ_1m += s1.successes;
    if s1.p99_latency_ms > max_p99_1m { max_p99_1m = s1.p99_latency_ms; }
    req_5m += s5.requests;
    succ_5m += s5.successes;
  }
  AggregatedStats {
    requests_1m: req_1m,
    success_rate_1m: if req_1m > 0 { succ_1m as f64 / req_1m as f64 } else { 1.0 },
    p99_latency_1m: max_p99_1m,
    requests_5m: req_5m,
    success_rate_5m: if req_5m > 0 { succ_5m as f64 / req_5m as f64 } else { 1.0 },
  }
}

// ========== 静态配置 ==========

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ProxyStaticConfig {
  pub id: i32,
  #[serde(default)]
  pub tenant_id: i32,
  pub name: String,
  pub url: String,
  pub status: i8,       // 1=ENABLED, 2=DISABLED, 3=FAULT
  pub is_healthy: bool,
  pub base_weight: i32,
  pub tier: i8,
  pub group_ids: Vec<i32>,
  pub soft_concurrency_limit: i32,
  pub hard_concurrency_limit: i32,
  // 到期回退（[人工决策-2026-06-14] 对齐 NestJS ProxyStaticConfig，跨域只读消费：mod_relay sub2api maintenance 据此扫描到期代理并回退绑定账号）
  pub expires_at_ms: Option<u64>, // 到期时间(epoch ms)，空=永不过期
  pub fallback_mode: String,      // none(不动)/direct(直连)/proxy(切备用)
  pub backup_proxy_id: Option<i32>, // fallback_mode=proxy 时切到的备用代理 ID
  pub expiry_warn_days: i32,      // 到期前预警天数(0=不预警)
}

impl ProxyStaticConfig {
  pub fn is_eligible(&self) -> bool {
    self.status == 1 && self.is_healthy
  }
}

// 到期代理回退指令（[人工决策-2026-06-14] 对齐 NestJS ExpiredProxyFallback，跨域只读：mod_relay 据此回退绑定账号）
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ExpiredProxyFallback {
  pub id: i32,
  pub fallback_mode: String,
  pub backup_proxy_id: Option<i32>,
}

// ========== 分组配置 ==========

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ProxyGroupConfig {
  pub id: i32,
  #[serde(default)]
  pub tenant_id: i32,
  pub name: String,
  pub description: String,
  pub status: i8,  // 1=启用 0=禁用
  pub sort: i32,
}

// ========== context_key 派生 ==========

static HOST_TO_CONTEXT: LazyLock<HashMap<&'static str, &'static str>> = LazyLock::new(|| {
  HashMap::from([
    ("api.openai.com", "openai"),
    ("api.anthropic.com", "anthropic"),
    ("generativelanguage.googleapis.com", "gemini"),
    ("q.us-east-1.amazonaws.com", "kiro"),
    ("codewhisperer.us-east-1.amazonaws.com", "kiro"),
    ("integrate.api.nvidia.com", "nvidia"),
    ("codex.openai.com", "codex"),
  ])
});

pub fn derive_context_key(base_url: &str) -> &'static str {
  if let Ok(parsed) = url::Url::parse(base_url) {
    if let Some(host) = parsed.host_str() {
      if let Some(&ctx) = HOST_TO_CONTEXT.get(host) {
        return ctx;
      }
    }
  }
  "default"
}

pub fn validate_context_key(key: &str) -> bool {
  !key.is_empty() && key.len() <= 30 && key.bytes().all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'_')
}

// ========== 路由表 ==========

#[derive(Debug, Clone)]
pub struct WeightedProxy {
  pub proxy_id: i32,
  pub url: String,
  pub weight: i32,
}

#[derive(Debug, Clone)]
pub struct RouteEntry {
  pub proxies: Vec<WeightedProxy>,
  total_weight: i32,
}

impl RouteEntry {
  pub fn new(proxies: Vec<WeightedProxy>) -> Self {
    let total_weight = proxies.iter().map(|p| p.weight).sum();
    Self { proxies, total_weight }
  }

  // 加权随机选择
  pub fn select(&self) -> Option<&WeightedProxy> {
    if self.proxies.is_empty() || self.total_weight <= 0 { return None; }
    let mut r = rand::random_range(0..self.total_weight);
    for p in &self.proxies {
      r -= p.weight;
      if r < 0 { return Some(p); }
    }
    self.proxies.last()
  }
}

// ========== 代理池运行态管理器 ==========

pub struct ProxyPoolRuntime {
  // 静态配置
  pub proxy_configs: HashMap<i32, ProxyStaticConfig>,
  pub group_configs: HashMap<i32, ProxyGroupConfig>,   // groupId → 分组元数据
  pub group_proxy_ids: HashMap<i32, Vec<i32>>, // groupId → [proxyId]
  // 运行态
  pub proxy_states: HashMap<String, ProxyRuntimeState>, // "proxyId:contextKey"
  // 路由表
  pub route_table: HashMap<String, RouteEntry>,    // "groupId:contextKey"
  pub fallback_table: HashMap<i32, RouteEntry>,    // groupId
  tenant_proxy_ids: HashMap<i32, HashSet<i32>>,
  tenant_group_ids: HashMap<i32, HashSet<i32>>,
  proxy_state_keys: HashMap<i32, HashSet<String>>,
  group_route_keys: HashMap<i32, HashSet<String>>,
}

impl ProxyPoolRuntime {
  pub fn new() -> Self {
    Self {
      proxy_configs: HashMap::new(),
      group_configs: HashMap::new(),
      group_proxy_ids: HashMap::new(),
      proxy_states: HashMap::new(),
      route_table: HashMap::new(),
      fallback_table: HashMap::new(),
      tenant_proxy_ids: HashMap::new(),
      tenant_group_ids: HashMap::new(),
      proxy_state_keys: HashMap::new(),
      group_route_keys: HashMap::new(),
    }
  }

  pub fn clear_configs(&mut self) {
    self.proxy_configs.clear();
    self.group_configs.clear();
    self.tenant_proxy_ids.clear();
    self.tenant_group_ids.clear();
  }

  pub fn insert_proxy_config(&mut self, id: i32, config: ProxyStaticConfig) {
    if let Some(old) = self.proxy_configs.get(&id) {
      if let Some(ids) = self.tenant_proxy_ids.get_mut(&old.tenant_id) { ids.remove(&id); }
    }
    self.tenant_proxy_ids.entry(config.tenant_id).or_default().insert(id);
    self.proxy_configs.insert(id, config);
  }

  pub fn insert_group_config(&mut self, id: i32, group: ProxyGroupConfig) {
    if let Some(old) = self.group_configs.get(&id) {
      if let Some(ids) = self.tenant_group_ids.get_mut(&old.tenant_id) { ids.remove(&id); }
    }
    self.tenant_group_ids.entry(group.tenant_id).or_default().insert(id);
    self.group_configs.insert(id, group);
  }

  pub fn insert_proxy_state(&mut self, key: String, state: ProxyRuntimeState) {
    self.proxy_state_keys.entry(state.proxy_id).or_default().insert(key.clone());
    self.proxy_states.insert(key, state);
  }

  pub fn remove_proxy_state(&mut self, key: &str) -> Option<ProxyRuntimeState> {
    let old = self.proxy_states.remove(key)?;
    if let Some(keys) = self.proxy_state_keys.get_mut(&old.proxy_id) { keys.remove(key); }
    Some(old)
  }

  fn tenant_configs(&self, tenant_id: Option<i32>) -> Vec<&ProxyStaticConfig> {
    match tenant_id {
      None => self.proxy_configs.values().collect(),
      Some(tid) => self.tenant_proxy_ids.get(&tid).into_iter().flatten()
        .filter_map(|id| self.proxy_configs.get(id)).collect(),
    }
  }

  fn remove_route(&mut self, group_id: i32, key: &str) {
    self.route_table.remove(key);
    if let Some(keys) = self.group_route_keys.get_mut(&group_id) { keys.remove(key); }
  }

  // 获取分组内可用代理
  fn get_group_eligible_proxies(&self, group_id: i32) -> Vec<&ProxyStaticConfig> {
    self.group_proxy_ids.get(&group_id)
      .map(|ids| ids.iter()
        .filter_map(|id| self.proxy_configs.get(id))
        .filter(|c| self.group_configs.get(&group_id).is_some_and(|g| g.tenant_id == c.tenant_id))
        .filter(|c| c.is_eligible())
        .collect())
      .unwrap_or_default()
  }

  // 重建 fallback 路由表（静态权重）
  pub fn rebuild_fallback_table(&mut self) {
    self.fallback_table.clear();
    let group_ids: Vec<i32> = self.group_proxy_ids.keys().copied().collect();
    for group_id in group_ids {
      // 禁用分组不参与路由
      if self.group_configs.get(&group_id).map_or(true, |g| g.status != 1) { continue; }
      let proxies: Vec<WeightedProxy> = self.get_group_eligible_proxies(group_id)
        .into_iter()
        .map(|c| WeightedProxy { proxy_id: c.id, url: c.url.clone(), weight: c.base_weight })
        .filter(|p| p.weight > 0)
        .collect();
      if !proxies.is_empty() {
        self.fallback_table.insert(group_id, RouteEntry::new(proxies));
      }
    }
  }

  // 重建单个 context 路由条目（动态权重）
  pub fn rebuild_context_route_entry(&mut self, group_id: i32, context_key: &str) {
    // 禁用分组不参与路由（对齐 NestJS: group.status !== 1 跳过）
    if self.group_configs.get(&group_id).map_or(true, |g| g.status != 1) {
      self.remove_route(group_id, &format!("{group_id}:{context_key}"));
      return;
    }
    // 先收集 eligible 信息到临时 Vec，解除对 self 的不可变借用
    let eligible_info: Vec<(i32, i32, String)> = self.get_group_eligible_proxies(group_id)
      .into_iter()
      .map(|c| (c.id, c.base_weight, c.url.clone()))
      .collect();
    let mut proxies = Vec::new();
    for (id, base_weight, url) in eligible_info {
      let state_key = format!("{id}:{context_key}");
      let weight = if let Some(state) = self.proxy_states.get_mut(&state_key) {
        compute_dynamic_weight(base_weight, state, None)
      } else {
        base_weight
      };
      if weight > 0 {
        proxies.push(WeightedProxy { proxy_id: id, url, weight });
      }
    }
    let key = format!("{group_id}:{context_key}");
    if !proxies.is_empty() {
      self.group_route_keys.entry(group_id).or_default().insert(key.clone());
      self.route_table.insert(key, RouteEntry::new(proxies));
    } else {
      self.remove_route(group_id, &key);
    }
  }

  // 全量重建路由表
  pub fn rebuild_all_route_tables(&mut self) {
    self.route_table.clear();
    self.group_route_keys.clear();
    self.rebuild_fallback_table();
    // 收集所有 context keys
    let context_keys: Vec<String> = self.proxy_states.values()
      .map(|s| s.context_key.clone())
      .collect::<std::collections::HashSet<_>>()
      .into_iter()
      .collect();
    let group_ids: Vec<i32> = self.group_proxy_ids.keys().copied().collect();
    for group_id in &group_ids {
      // 禁用分组跳过（rebuild_context_route_entry 内部也会过滤，这里减少无用计算）
      if self.group_configs.get(group_id).map_or(true, |g| g.status != 1) { continue; }
      for context_key in &context_keys {
        self.rebuild_context_route_entry(*group_id, context_key);
      }
    }
  }

  // 选择代理（优先 context 路由，降级 fallback）
  pub fn select_proxy(&self, tenant_id: Option<i32>, group_id: i32, context_key: &str) -> Option<&WeightedProxy> {
    let group = self.group_configs.get(&group_id)?;
    if tenant_id.is_some_and(|tid| group.tenant_id != tid) { return None; }
    let key = format!("{group_id}:{context_key}");
    self.route_table.get(&key)
      .and_then(|e| e.select())
      .or_else(|| self.fallback_table.get(&group_id).and_then(|e| e.select()))
      .filter(|p| self.proxy_configs.get(&p.proxy_id).is_some_and(|c| tenant_id.is_none_or(|tid| c.tenant_id == tid)))
  }

  // 记录请求结果并更新权重
  pub fn record_result(
    &mut self,
    proxy_id: i32,
    context_key: &str,
    success: bool,
    latency_ms: u64,
    status_code: Option<u16>,
  ) {
    let state_key = format!("{proxy_id}:{context_key}");
    self.proxy_state_keys.entry(proxy_id).or_default().insert(state_key.clone());
    let state = self.proxy_states.entry(state_key)
      .or_insert_with(|| ProxyRuntimeState::new(proxy_id, context_key.to_string()));

    let old_weight = state.weight;
    state.record(success, latency_ms, status_code);

    // 重新计算权重
    let base_weight = self.proxy_configs.get(&proxy_id)
      .map(|c| c.base_weight)
      .unwrap_or(30);
    let new_weight = compute_dynamic_weight(base_weight, state, None);
    state.weight = new_weight;

    // 权重变化 >= 10 或状态变化时局部重建路由表
    if (new_weight - old_weight).abs() >= 10 || (old_weight > 0) != (new_weight > 0) {
      let group_ids = self.proxy_configs.get(&proxy_id).map(|c| c.group_ids.clone());
      if let Some(group_ids) = group_ids {
        for group_id in &group_ids {
          self.rebuild_context_route_entry(*group_id, context_key);
        }
      }
    }
  }

  // 健康状态变更 → 更新配置 + 慢启动 + 重建路由（含 context 路由）
  pub fn on_health_changed(&mut self, proxy_id: i32, healthy: bool) {
    if let Some(config) = self.proxy_configs.get_mut(&proxy_id) {
      config.is_healthy = healthy;
    }
    if healthy {
      let keys: Vec<String> = self.proxy_state_keys.get(&proxy_id).into_iter().flatten().cloned().collect();
      for key in keys {
        if let Some(state) = self.proxy_states.get_mut(&key) {
          state.slow_start.start();
        }
      }
    }
    // 重建该代理关联的所有路由（对齐 NestJS rebuildProxyRouteEntries）
    self.rebuild_proxy_route_entries(proxy_id);
  }

  // 重建单个代理关联的所有路由条目（fallback + context）
  // 对齐 NestJS rebuildProxyRouteEntries(proxyId)
  pub fn rebuild_proxy_route_entries(&mut self, proxy_id: i32) {
    let group_ids = match self.proxy_configs.get(&proxy_id) {
      Some(c) => c.group_ids.clone(),
      None => return,
    };
    let context_keys: Vec<String> = self.proxy_states.values()
      .map(|s| s.context_key.clone())
      .collect::<std::collections::HashSet<_>>()
      .into_iter()
      .collect();
    for group_id in &group_ids {
      // 禁用分组不参与路由
      if self.group_configs.get(group_id).map_or(true, |g| g.status != 1) {
        self.fallback_table.remove(group_id);
        continue;
      }
      // 重建 fallback
      let eligible: Vec<WeightedProxy> = self.get_group_eligible_proxies(*group_id)
        .into_iter()
        .map(|c| WeightedProxy { proxy_id: c.id, url: c.url.clone(), weight: c.base_weight })
        .filter(|p| p.weight > 0)
        .collect();
      if !eligible.is_empty() {
        self.fallback_table.insert(*group_id, RouteEntry::new(eligible));
      } else {
        self.fallback_table.remove(group_id);
      }
      // 重建所有 context 路由
      for context_key in &context_keys {
        self.rebuild_context_route_entry(*group_id, context_key);
      }
    }
  }

  // 获取路由统计摘要（对齐 NestJS getRouteStats 响应格式）
  pub fn get_route_stats(&self, tenant_id: Option<i32>) -> serde_json::Value {
    let visible = self.tenant_configs(tenant_id);
    let groups: Vec<i32> = match tenant_id {
      None => self.group_configs.keys().copied().collect(),
      Some(tid) => self.tenant_group_ids.get(&tid).into_iter().flatten().copied().collect(),
    };
    let states: Vec<_> = visible.iter().flat_map(|p| self.proxy_state_keys.get(&p.id).into_iter().flatten())
      .filter_map(|key| self.proxy_states.get(key)).collect();
    let context_keys: Vec<String> = states.iter()
      .map(|s| s.context_key.clone())
      .collect::<std::collections::HashSet<_>>()
      .into_iter()
      .collect();
    serde_json::json!({
      "routeTableSize": groups.iter().map(|id| self.group_route_keys.get(id).map_or(0, |keys| keys.len())).sum::<usize>(),
      "fallbackTableSize": groups.iter().filter(|id| self.fallback_table.contains_key(id)).count(),
      "proxyStatesSize": states.len(),
      "contextKeys": context_keys,
    })
  }

  // 获取单个代理的 context 统计（对齐 NestJS getProxyContextStats 响应格式）
  pub fn get_context_stats(&mut self, proxy_id: i32, tenant_id: Option<i32>) -> Vec<serde_json::Value> {
    if !self.proxy_configs.get(&proxy_id).is_some_and(|p| tenant_id.is_none_or(|tid| p.tenant_id == tid)) { return vec![]; }
    let keys: Vec<String> = self.proxy_state_keys.get(&proxy_id).into_iter().flatten().cloned().collect();
    keys.into_iter().filter_map(|key| {
      let state = self.proxy_states.get_mut(&key)?;
      let stats_5m = state.window_5m.stats();
      Some(serde_json::json!({
        "contextKey": state.context_key,
        "weight": state.weight,
        "successRate": stats_5m.success_rate,
        "avgLatencyMs": stats_5m.avg_latency_ms,
        "circuitState": match state.circuit_breaker.state {
          CircuitState::Closed => "closed",
          CircuitState::HalfOpen => "half_open",
          CircuitState::Open => "open",
        },
        "requests": stats_5m.requests,
      }))
    }).collect()
  }

  // 已到期且配置了回退的代理（expires_at<now 且 fallback_mode!='none'），供 mod_relay sub2api maintenance 回退绑定账号
  // [人工决策-2026-06-14] 对齐 NestJS getExpiredProxies
  pub fn get_expired_proxies(&self, now_ms: u64, tenant_id: Option<i32>) -> Vec<ExpiredProxyFallback> {
    let mut result = Vec::new();
    for config in self.tenant_configs(tenant_id) {
      if config.fallback_mode == "none" { continue; }
      match config.expires_at_ms {
        Some(ms) if ms < now_ms => result.push(ExpiredProxyFallback {
          id: config.id,
          fallback_mode: config.fallback_mode.clone(),
          backup_proxy_id: config.backup_proxy_id,
        }),
        _ => continue,
      }
    }
    result
  }

  // 即将到期代理数（now < expires_at <= now + expiry_warn_days*86400000，供告警/展示）
  // [人工决策-2026-06-14] 对齐 NestJS countExpiringSoon
  pub fn count_expiring_soon(&self, now_ms: u64, tenant_id: Option<i32>) -> usize {
    let mut count = 0;
    for config in self.tenant_configs(tenant_id) {
      if config.expiry_warn_days <= 0 { continue; }
      let Some(ms) = config.expires_at_ms else { continue; };
      if ms <= now_ms { continue; }
      if ms <= now_ms + config.expiry_warn_days as u64 * 86_400_000 { count += 1; }
    }
    count
  }
}

// ========== 统计日志 / 累计增量（对标 NestJS ProxyRequestLogEntry / ProxySwitchLogEntry / mysqlDelta） ==========

// 传输层错误分类（无 status_code 即连接失败）
// 对标 NestJS classifyProxyErrorFromStatus
pub fn classify_proxy_error_from_status(status_code: Option<u16>) -> &'static str {
  match status_code {
    None => "connect",
    Some(429) => "429",
    Some(s) if s >= 500 => "5xx",
    Some(408) | Some(504) => "timeout",
    Some(_) => "other",
  }
}

// ClickHouse biz_proxy_request_log 一行（请求级明细，传输层口径）
#[derive(Debug, Clone)]
pub struct ProxyRequestLogEntry {
  pub timestamp_ms: u64,     // 事件时间(ms)
  pub tenant_id: i32,
  pub proxy_id: i32,
  pub context_key: String,
  pub ok: u8,                // 1=传输成功 0=传输失败
  pub latency_ms: u64,
  pub error_type: String,    // ok / connect / timeout / 429 / 5xx / other / goaway
}

// ClickHouse biz_proxy_switch_log 一行（代理切换事件）
#[derive(Debug, Clone)]
pub struct ProxySwitchLogEntry {
  pub event_time: String,    // ISO8601
  pub tenant_id: i32,
  pub proxy_id_from: i32,
  pub proxy_id_to: i32,
  pub context_key: String,
  pub switch_source: String,
  pub channel_id: i32,
  pub channel_key_id: i32,
  pub reason: String,
  pub detail: String,
}

// MySQL biz_proxy 主表累计增量（按 proxy_id 聚合，60s 回写）
#[derive(Debug, Clone, Default)]
pub struct ProxyMysqlDelta {
  pub requests: i64,
  pub successes: i64,
  pub total_latency_ms: u64,
}
