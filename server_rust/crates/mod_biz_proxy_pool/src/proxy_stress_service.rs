use std::collections::HashMap;
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, AtomicU32, Ordering};
use std::time::{Duration, Instant};

use fred::prelude::*;
use sea_orm::{EntityTrait, QueryFilter};
use serde_json::{json, Value};
use uuid::Uuid;

use qadmin_core::error::{AppError, AppResult, IntoCacheError, IntoDatabaseError};
use qadmin_infra::app_state::AppState;
use qadmin_mod_base_tenant::tenant_context;

use crate::entities::biz_proxy;
use crate::proxy_dto::{PresetTarget, StressStartResult, StressTestRequestBody};
use crate::redis_keys;
use crate::proxy_service::tenant_filter;

const PRESET_TARGETS: [PresetTarget; 6] = [
  PresetTarget { id: "google", label: "Google", url: "https://www.google.com", method: "HEAD" },
  PresetTarget { id: "cloudflare", label: "Cloudflare", url: "https://1.1.1.1/cdn-cgi/trace", method: "GET" },
  PresetTarget { id: "openai", label: "OpenAI API", url: "https://api.openai.com/v1/models", method: "GET" },
  PresetTarget { id: "anthropic", label: "Anthropic API", url: "https://api.anthropic.com/v1/messages", method: "GET" },
  PresetTarget { id: "gemini", label: "Gemini API", url: "https://generativelanguage.googleapis.com/$discovery/rest", method: "GET" },
  PresetTarget { id: "httpbin", label: "HTTPBin", url: "https://httpbin.org/get", method: "GET" },
];

pub struct ProxyStressService;

pub struct StressTaskSubscription {
  rx: tokio::sync::mpsc::Receiver<String>,
  cancel: Option<tokio::sync::oneshot::Sender<()>>,
}

impl StressTaskSubscription {
  pub async fn recv(&mut self) -> Option<String> {
    self.rx.recv().await
  }
}

impl Drop for StressTaskSubscription {
  fn drop(&mut self) {
    if let Some(cancel) = self.cancel.take() {
      let _ = cancel.send(());
    }
  }
}

impl ProxyStressService {
  pub async fn list_tasks(state: &AppState) -> AppResult<Vec<Value>> {
    let tenant_id = tenant_context::tenant_for_insert();
    let index_key = redis_keys::stress_tenant_tasks(tenant_id);
    let task_ids: Vec<String> = state.redis.smembers(&index_key).await.cache_err()?;
    let mut tasks = Vec::new();
    if task_ids.is_empty() { return Ok(tasks); }
    let pipe = state.redis.next().pipeline();
    for task_id in &task_ids {
      let _: () = pipe.hgetall(redis_keys::stress_task(task_id)).await.cache_err()?;
    }
    let rows: Vec<HashMap<String, String>> = pipe.all().await.cache_err()?;
    let mut stale = Vec::new();
    for (task_id, data) in task_ids.into_iter().zip(rows) {
        if data.get("status").map(|v| v.as_str()) != Some("running") || data.get("tenantId").and_then(|v| v.parse::<i32>().ok()).unwrap_or(0) != tenant_id {
          stale.push(task_id);
          continue;
        }
        tasks.push(json!({
          "taskId": task_id,
          "status": data.get("status").cloned().unwrap_or_default(),
          "createdAt": data.get("createdAt").and_then(|v| v.parse::<i64>().ok()).unwrap_or(0),
          "proxyId": data.get("proxyId").and_then(|v| v.parse::<i32>().ok()).unwrap_or(0),
          "mode": data.get("mode").cloned().unwrap_or_default(),
        }));
    }
    if !stale.is_empty() { state.redis.srem::<(), _, _>(&index_key, stale).await.cache_err()?; }

    tasks.sort_by(|a, b| {
      let a_created = a.get("createdAt").and_then(|v| v.as_i64()).unwrap_or(0);
      let b_created = b.get("createdAt").and_then(|v| v.as_i64()).unwrap_or(0);
      b_created.cmp(&a_created)
    });
    Ok(tasks)
  }

  pub fn preset_targets() -> Vec<PresetTarget> {
    PRESET_TARGETS.to_vec()
  }

  pub async fn start_task(state: &AppState, body: StressTestRequestBody) -> AppResult<StressStartResult> {
    let tenant_id = tenant_context::tenant_for_insert();
    let proxy_id = body.proxy_id.unwrap_or(0);
    if proxy_id <= 0 {
      return Err(AppError::BadRequest("proxyId 必填".to_string()));
    }
    let mode = normalize_mode(body.mode.as_deref())?;

    let proxy = biz_proxy::Entity::find_by_id(proxy_id)
      .filter(tenant_filter(biz_proxy::Column::TenantId))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| qadmin_core::i18n::biz("NOT_FOUND", None))?;
    if mode == "socks_diag" {
      validate_socks_diag_proxy(&proxy.url)?;
      return Err(AppError::Validation("SOCKS 诊断需要真实握手拆分/IP 轮转/DNS/长连接/复用测试，Rust 当前未实现，拒绝返回占位结果".to_string()));
    }

    let active_count: i64 = state
      .redis
      .incr(redis_keys::stress_active_count())
      .await
      .cache_err()?;
    if active_count > redis_keys::MAX_STRESS_CONCURRENT_TASKS {
      state
        .redis
        .decr::<i64, _>(redis_keys::stress_active_count())
        .await
        .cache_err()?;
      return Err(AppError::Validation(format!(
        "最多同时运行 {} 个压测任务",
        redis_keys::MAX_STRESS_CONCURRENT_TASKS
      )));
    }
    state
      .redis
      .expire::<(), _>(
        redis_keys::stress_active_count(),
        redis_keys::TTL_STRESS_ACTIVE_COUNT as i64,
        None,
      )
      .await
      .cache_err()?;

    let task_id = Uuid::new_v4().simple().to_string();
    let ticket = Uuid::new_v4().simple().to_string();
    let task_key = redis_keys::stress_task(&task_id);
    let created_at = chrono::Utc::now().timestamp_millis().to_string();

    state
      .redis
      .hset::<(), _, _>(
        &task_key,
        vec![
          ("status".to_string(), "running".to_string()),
          ("ticket".to_string(), ticket.clone()),
          ("tenantId".to_string(), tenant_id.to_string()),
          ("createdAt".to_string(), created_at),
          ("proxyId".to_string(), proxy_id.to_string()),
          ("mode".to_string(), mode),
        ],
      )
      .await
      .cache_err()?;
    state
      .redis
      .expire::<(), _>(&task_key, redis_keys::TTL_STRESS_TASK as i64, None)
      .await
      .cache_err()?;

    let index_key = redis_keys::stress_tenant_tasks(tenant_id);
    state.redis.sadd::<(), _, _>(&index_key, task_id.as_str()).await.cache_err()?;
    state.redis.expire::<(), _>(&index_key, redis_keys::TTL_STRESS_TASK as i64, None).await.cache_err()?;

    let state_for_task = state.clone();
    let task_id_for_task = task_id.clone();
    tokio::spawn(async move {
      if let Err(e) = Self::run_task(state_for_task.clone(), task_id_for_task.clone(), proxy, body).await {
        tracing::error!("代理压测任务失败 task_id={task_id_for_task}: {e}");
        let task_key = redis_keys::stress_task(&task_id_for_task);
        let channel = redis_keys::stress_progress_channel(&task_id_for_task);
        let err_msg = e.to_string();
        let _ = state_for_task
          .redis
          .hset::<(), _, _>(
            &task_key,
            vec![
              ("status".to_string(), "error".to_string()),
              ("error".to_string(), err_msg.clone()),
            ],
          )
          .await;
        let _ = state_for_task
          .redis
          .expire::<(), _>(&task_key, redis_keys::TTL_STRESS_TASK as i64, None)
          .await;
        let _ = state_for_task
          .redis
          .next()
          .publish::<i64, _, _>(&channel, json!({ "type": "error", "data": { "error": err_msg } }).to_string())
          .await;
        let _ = state_for_task
          .redis
          .decr::<i64, _>(redis_keys::stress_active_count())
          .await;
        if let Err(e) = state_for_task.redis.srem::<(), _, _>(&index_key, task_id_for_task.as_str()).await {
          tracing::error!("清理租户压测任务索引失败: {e}");
        }
      }
    });

    Ok(StressStartResult { task_id, ticket })
  }

  pub async fn stop_task(state: &AppState, task_id: &str) -> AppResult<Option<String>> {
    let task_key = redis_keys::stress_task(task_id);
    let task: HashMap<String, String> = state.redis.hgetall(&task_key).await.cache_err()?;
    if task.get("tenantId").and_then(|v| v.parse::<i32>().ok()).unwrap_or(0) != tenant_context::tenant_for_insert() {
      return Err(qadmin_core::i18n::biz("NOT_FOUND", None));
    }
    let status = task.get("status").cloned();
    let Some(status) = status else { return Ok(Some("任务不存在或已完成".to_string())) };
    if status != "running" {
      return Ok(Some(format!("任务状态为 {status}，无法停止")));
    }
    state
      .redis
      .next()
      .publish::<i64, _, _>(&redis_keys::stress_stop_channel(task_id), "stop")
      .await
      .cache_err()?;
    state
      .redis
      .hset::<(), _, _>(&task_key, vec![("status".to_string(), "stopping".to_string())])
      .await
      .cache_err()?;
    state.redis.expire::<(), _>(&task_key, redis_keys::TTL_STRESS_TASK as i64, None).await.cache_err()?;
    Ok(None)
  }

  pub async fn get_task_data(state: &AppState, task_id: &str) -> AppResult<HashMap<String, String>> {
    state
      .redis
      .hgetall(redis_keys::stress_task(task_id))
      .await
      .cache_err()
  }

  pub async fn subscribe_task(
    state: &AppState,
    task_id: &str,
  ) -> AppResult<StressTaskSubscription> {
    let channel = redis_keys::stress_progress_channel(task_id);
    let config = state.redis.client_config();
    let subscriber = fred::clients::SubscriberClient::new(config, None, None, None);
    subscriber.init().await.cache_err()?;
    let mut message_rx = subscriber.message_rx();
    subscriber.subscribe(channel.clone()).await.cache_err()?;
    let (tx, rx) = tokio::sync::mpsc::channel::<String>(64);
    let (cancel_tx, mut cancel_rx) = tokio::sync::oneshot::channel::<()>();
    tokio::spawn(async move {
      let _subscriber = subscriber;
      loop {
        tokio::select! {
          _ = &mut cancel_rx => break,
          message = message_rx.recv() => {
            let Ok(message) = message else { break };
            let msg_channel: String = message.channel.to_string();
            if msg_channel != channel { continue }
            let payload: String = message.value.convert().unwrap_or_default();
            if payload.is_empty() { continue }
            if tx.send(payload).await.is_err() { break }
          }
        }
      }
    });
    Ok(StressTaskSubscription { rx, cancel: Some(cancel_tx) })
  }

  async fn run_task(state: AppState, task_id: String, proxy: biz_proxy::Model, body: StressTestRequestBody) -> AppResult<()> {
    let method = normalize_method(body.method.as_deref());
    let request_method = reqwest::Method::from_bytes(method.as_bytes())
      .map_err(|e| AppError::Validation(format!("无效的请求方法: {e}")))?;
    let mode = normalize_mode(body.mode.as_deref())?;
    let target_url = choose_target_url(&mode, &body);
    let total = choose_total(&mode, &body);
    let concurrency = if mode == "bandwidth" || mode == "socks_diag" { 1 } else { body.concurrency.unwrap_or(50).clamp(1, 500) };
    let timeout_sec = body.timeout_sec.unwrap_or(15).clamp(1, 60);
    let task_key = redis_keys::stress_task(&task_id);
    let progress_channel = redis_keys::stress_progress_channel(&task_id);
    let stop_channel = redis_keys::stress_stop_channel(&task_id);
    let stop_config = state.redis.client_config();
    let stop_subscriber = fred::clients::SubscriberClient::new(stop_config, None, None, None);
    stop_subscriber.init().await.cache_err()?;
    let mut stop_rx = stop_subscriber.message_rx();
    stop_subscriber.subscribe(stop_channel).await.cache_err()?;

    let started_at = Instant::now();
    let client = reqwest::Client::builder()
      .proxy(reqwest::Proxy::all(&proxy.url).map_err(|e| AppError::Validation(format!("无效代理 URL: {e}")))?)
      .timeout(std::time::Duration::from_secs(timeout_sec))
      .build()
      .map_err(|e| AppError::Internal(format!("创建 HTTP 客户端失败: {e}")))?;

    let stop_requested = Arc::new(AtomicBool::new(false));
    let stop_requested_for_sub = stop_requested.clone();
    let stop_listener = tokio::spawn(async move {
      while stop_rx.recv().await.is_ok() {
        stop_requested_for_sub.store(true, Ordering::Relaxed);
        break;
      }
    });

    if mode == "step" {
      let (stats, step_results, final_concurrency) = run_step_mode(
        state.clone(),
        task_key.clone(),
        progress_channel.clone(),
        client,
        request_method,
        target_url.clone(),
        body.steps.clone(),
        body.step_seconds,
        stop_requested.clone(),
      )
      .await?;
      stop_listener.abort();
      let was_stopped = stop_requested.load(Ordering::Relaxed);
      let result = add_steps_result(
        build_result(&proxy, &target_url, &mode, started_at.elapsed().as_millis() as u64, final_concurrency, &stats),
        step_results,
        None,
      );
      return publish_terminal(&state, &task_id, if was_stopped { "stopped" } else { "done" }, result).await;
    }

    if mode == "explore" {
      let (stats, step_results, final_concurrency, max_concurrency) = run_explore_mode(
        state.clone(),
        task_key.clone(),
        progress_channel.clone(),
        client,
        request_method,
        target_url.clone(),
        body.duration_sec,
        body.step_seconds,
        body.error_threshold,
        body.latency_threshold,
        stop_requested.clone(),
      )
      .await?;
      stop_listener.abort();
      let was_stopped = stop_requested.load(Ordering::Relaxed);
      let result = add_steps_result(
        build_result(&proxy, &target_url, &mode, started_at.elapsed().as_millis() as u64, final_concurrency, &stats),
        step_results,
        Some(max_concurrency),
      );
      return publish_terminal(&state, &task_id, if was_stopped { "stopped" } else { "done" }, result).await;
    }

    let stats = Arc::new(tokio::sync::Mutex::new(StressStats::default()));
    let progress_handle = start_progress_publisher(
      state.clone(),
      task_key.clone(),
      progress_channel.clone(),
      stats.clone(),
      stop_requested.clone(),
      total,
      concurrency,
      started_at,
    );

    run_parallel_requests(
      client,
      request_method,
      target_url.clone(),
      total,
      mode.clone(),
      concurrency,
      body.duration_sec.unwrap_or(15).clamp(1, 300),
      stats.clone(),
      stop_requested.clone(),
    )
    .await?;

    stop_listener.abort();
    let was_stopped = stop_requested.load(Ordering::Relaxed);
    stop_requested.store(true, Ordering::Relaxed);
    let _ = progress_handle.await;
    let final_stats = stats.lock().await.clone();
    let result = build_result(&proxy, &target_url, &mode, started_at.elapsed().as_millis() as u64, concurrency, &final_stats);
    if mode == "bandwidth" {
      publish_terminal(&state, &task_id, if was_stopped { "stopped" } else { "done" }, add_bandwidth_result(result, &final_stats)).await
    } else {
      publish_terminal(&state, &task_id, if was_stopped { "stopped" } else { "done" }, result).await
    }
  }

}

#[derive(Clone, Default)]
struct StressStats {
  latencies: Vec<u64>,
  success_count: u64,
  fail_count: u64,
  error_breakdown: HashMap<String, u64>,
  bandwidth_samples: Vec<BandwidthSample>,
}

#[derive(Clone)]
struct BandwidthSample {
  bytes: u64,
  time_ms: u64,
  speed_mbps: f64,
}

impl StressStats {
  fn completed(&self) -> u64 { self.success_count + self.fail_count }

  fn merge(&mut self, other: &StressStats) {
    self.latencies.extend(other.latencies.iter().copied());
    self.success_count += other.success_count;
    self.fail_count += other.fail_count;
    for (error_type, count) in &other.error_breakdown {
      *self.error_breakdown.entry(error_type.clone()).or_insert(0) += *count;
    }
    self.bandwidth_samples.extend(other.bandwidth_samples.iter().cloned());
  }

  fn record_success(&mut self, latency: u64) {
    self.latencies.push(latency);
    self.success_count += 1;
  }

  fn record_error(&mut self, error_type: String, latency: u64) {
    if latency > 0 { self.latencies.push(latency); }
    self.fail_count += 1;
    *self.error_breakdown.entry(error_type).or_insert(0) += 1;
  }

  fn record_bandwidth(&mut self, sample: BandwidthSample) {
    self.bandwidth_samples.push(sample);
  }
}

fn start_progress_publisher(
  state: AppState,
  task_key: String,
  progress_channel: String,
  stats: Arc<tokio::sync::Mutex<StressStats>>,
  stop_requested: Arc<AtomicBool>,
  total: u32,
  concurrency: u32,
  started_at: Instant,
) -> tokio::task::JoinHandle<()> {
  tokio::spawn(async move {
    let tenant_id = match state.redis.hget::<Option<i32>, _, _>(&task_key, "tenantId").await {
      Ok(value) => value.unwrap_or(0),
      Err(e) => { tracing::error!("读取压测任务租户失败: {e}"); return; }
    };
    let index_key = redis_keys::stress_tenant_tasks(tenant_id);
    let mut interval = tokio::time::interval(Duration::from_secs(1));
    loop {
      interval.tick().await;
      let task_status = state.redis.hget::<Option<String>, _, _>(&task_key, "status").await;
      match task_status {
        Ok(status) if status.as_deref() == Some("running") => {}
        Ok(_) => stop_requested.store(true, Ordering::Relaxed),
        Err(e) => tracing::error!("读取代理压测任务状态失败: {e}"),
      }

      let elapsed_ms = started_at.elapsed().as_millis() as u64;
      let (completed, snap) = {
        let stats = stats.lock().await;
        (
          stats.completed(),
          build_progress(
            stats.completed() as u32,
            total,
            elapsed_ms,
            concurrency,
            &stats.latencies,
            stats.success_count,
            stats.fail_count,
          ),
        )
      };
      if let Err(e) = state.redis.next().publish::<i64, _, _>(&progress_channel, snap.to_string()).await {
        tracing::error!("发布代理压测进度失败: {e}");
      }
      if let Err(e) = state.redis.expire::<(), _>(&task_key, redis_keys::TTL_STRESS_TASK as i64, None).await {
        tracing::error!("续期代理压测任务失败: {e}");
      }
      if let Err(e) = state.redis.expire::<(), _>(&index_key, redis_keys::TTL_STRESS_TASK as i64, None).await {
        tracing::error!("续租租户压测任务索引失败: {e}");
      }
      if let Err(e) = state.redis.expire::<(), _>(redis_keys::stress_active_count(), redis_keys::TTL_STRESS_ACTIVE_COUNT as i64, None).await {
        tracing::error!("续期代理压测活跃计数失败: {e}");
      }
      if stop_requested.load(Ordering::Relaxed) || (total > 0 && completed >= total as u64) { break; }
    }
  })
}

fn start_step_progress_publisher(
  state: AppState,
  task_key: String,
  progress_channel: String,
  stats: Arc<tokio::sync::Mutex<StressStats>>,
  stop_requested: Arc<AtomicBool>,
  segment_done: Arc<AtomicBool>,
  concurrency: u32,
  started_at: Instant,
) -> tokio::task::JoinHandle<()> {
  tokio::spawn(async move {
    let tenant_id = match state.redis.hget::<Option<i32>, _, _>(&task_key, "tenantId").await {
      Ok(value) => value.unwrap_or(0),
      Err(e) => { tracing::error!("读取压测任务租户失败: {e}"); return; }
    };
    let index_key = redis_keys::stress_tenant_tasks(tenant_id);
    let mut interval = tokio::time::interval(Duration::from_secs(1));
    loop {
      interval.tick().await;
      let task_status = state.redis.hget::<Option<String>, _, _>(&task_key, "status").await;
      match task_status {
        Ok(status) if status.as_deref() == Some("running") => {}
        Ok(_) => stop_requested.store(true, Ordering::Relaxed),
        Err(e) => tracing::error!("读取代理压测任务状态失败: {e}"),
      }

      let elapsed_ms = started_at.elapsed().as_millis() as u64;
      let snap = {
        let stats = stats.lock().await;
        build_progress(
          stats.completed() as u32,
          0,
          elapsed_ms,
          concurrency,
          &stats.latencies,
          stats.success_count,
          stats.fail_count,
        )
      };
      if let Err(e) = state.redis.next().publish::<i64, _, _>(&progress_channel, snap.to_string()).await {
        tracing::error!("发布代理压测进度失败: {e}");
      }
      if let Err(e) = state.redis.expire::<(), _>(&task_key, redis_keys::TTL_STRESS_TASK as i64, None).await {
        tracing::error!("续期代理压测任务失败: {e}");
      }
      if let Err(e) = state.redis.expire::<(), _>(&index_key, redis_keys::TTL_STRESS_TASK as i64, None).await {
        tracing::error!("续租租户压测任务索引失败: {e}");
      }
      if let Err(e) = state.redis.expire::<(), _>(redis_keys::stress_active_count(), redis_keys::TTL_STRESS_ACTIVE_COUNT as i64, None).await {
        tracing::error!("续期代理压测活跃计数失败: {e}");
      }
      if stop_requested.load(Ordering::Relaxed) || segment_done.load(Ordering::Relaxed) { break; }
    }
  })
}

async fn run_parallel_requests(
  client: reqwest::Client,
  method: reqwest::Method,
  target_url: String,
  total: u32,
  mode: String,
  concurrency: u32,
  duration_sec: u32,
  stats: Arc<tokio::sync::Mutex<StressStats>>,
  stop_requested: Arc<AtomicBool>,
) -> AppResult<()> {
  let next_index = Arc::new(AtomicU32::new(0));
  let is_time_based = matches!(mode.as_str(), "duration" | "explore");
  let is_bandwidth = mode == "bandwidth";
  let deadline = if is_time_based {
    Some(Instant::now() + Duration::from_secs(duration_sec as u64))
  } else {
    None
  };
  let worker_count = if deadline.is_some() { concurrency } else { concurrency.min(total.max(1)) };
  let mut join_set = tokio::task::JoinSet::new();

  for _ in 0..worker_count {
    let client = client.clone();
    let method = method.clone();
    let target_url = target_url.clone();
    let stats = stats.clone();
    let stop_requested = stop_requested.clone();
    let next_index = next_index.clone();
    join_set.spawn(async move {
      loop {
        if stop_requested.load(Ordering::Relaxed) { break; }
        if let Some(deadline) = deadline {
          if Instant::now() >= deadline { break; }
        } else {
          let index = next_index.fetch_add(1, Ordering::Relaxed);
          if index >= total { break; }
        }

        if is_bandwidth {
          record_bandwidth_request(&client, &target_url, stats.clone()).await;
        } else {
          record_http_request(&client, method.clone(), &target_url, stats.clone()).await;
        }
      }
    });
  }

  while let Some(join_result) = join_set.join_next().await {
    if let Err(e) = join_result {
      tracing::error!("代理压测 worker 退出异常: {e}");
    }
  }
  Ok(())
}

async fn run_step_mode(
  state: AppState,
  task_key: String,
  progress_channel: String,
  client: reqwest::Client,
  method: reqwest::Method,
  target_url: String,
  steps: Option<Vec<u32>>,
  step_seconds: Option<u32>,
  stop_requested: Arc<AtomicBool>,
) -> AppResult<(StressStats, Vec<Value>, u32)> {
  let step_list = normalize_steps(steps);
  let duration_sec = step_seconds.unwrap_or(10).clamp(1, 300);
  let mut all_stats = StressStats::default();
  let mut step_results = Vec::new();
  let mut final_concurrency = 0;

  for concurrency in step_list {
    if stop_requested.load(Ordering::Relaxed) { break; }
    let step_started_at = Instant::now();
    let step_stats = Arc::new(tokio::sync::Mutex::new(StressStats::default()));
    let segment_done = Arc::new(AtomicBool::new(false));
    let progress_handle = start_step_progress_publisher(
      state.clone(),
      task_key.clone(),
      progress_channel.clone(),
      step_stats.clone(),
      stop_requested.clone(),
      segment_done.clone(),
      concurrency,
      step_started_at,
    );
    run_parallel_requests(
      client.clone(),
      method.clone(),
      target_url.clone(),
      0,
      "duration".to_string(),
      concurrency,
      duration_sec,
      step_stats.clone(),
      stop_requested.clone(),
    )
    .await?;
    segment_done.store(true, Ordering::Relaxed);
    let _ = progress_handle.await;
    let step_snapshot = step_stats.lock().await.clone();
    all_stats.merge(&step_snapshot);
    let step_result = build_step_result(step_started_at.elapsed().as_millis() as u64, concurrency, &step_snapshot);
    state
      .redis
      .next()
      .publish::<i64, _, _>(&progress_channel, json!({ "type": "step_complete", "data": step_result.clone() }).to_string())
      .await
      .cache_err()?;
    step_results.push(step_result);
    final_concurrency = concurrency;
  }

  Ok((all_stats, step_results, final_concurrency))
}

async fn run_explore_mode(
  state: AppState,
  task_key: String,
  progress_channel: String,
  client: reqwest::Client,
  method: reqwest::Method,
  target_url: String,
  duration_sec: Option<u32>,
  step_seconds: Option<u32>,
  error_threshold: Option<f64>,
  latency_threshold: Option<u64>,
  stop_requested: Arc<AtomicBool>,
) -> AppResult<(StressStats, Vec<Value>, u32, u32)> {
  let total_duration_sec = duration_sec.unwrap_or(120).clamp(1, 300);
  let step_duration_sec = step_seconds.unwrap_or(10).clamp(1, 300);
  let error_threshold = error_threshold.unwrap_or(20.0);
  let latency_threshold = latency_threshold.unwrap_or(3000);
  let deadline = Instant::now() + Duration::from_secs(total_duration_sec as u64);
  let mut all_stats = StressStats::default();
  let mut step_results = Vec::new();
  let mut max_concurrency = 0;
  let mut concurrency = 5;

  while !stop_requested.load(Ordering::Relaxed) && Instant::now() < deadline {
    let remaining = deadline.saturating_duration_since(Instant::now());
    if remaining.is_zero() { break; }
    let run_duration = remaining.min(Duration::from_secs(step_duration_sec as u64));
    let step_started_at = Instant::now();
    let step_stats = Arc::new(tokio::sync::Mutex::new(StressStats::default()));
    let segment_done = Arc::new(AtomicBool::new(false));
    let progress_handle = start_step_progress_publisher(
      state.clone(),
      task_key.clone(),
      progress_channel.clone(),
      step_stats.clone(),
      stop_requested.clone(),
      segment_done.clone(),
      concurrency,
      step_started_at,
    );
    run_parallel_requests(
      client.clone(),
      method.clone(),
      target_url.clone(),
      0,
      "duration".to_string(),
      concurrency,
      run_duration.as_secs().max(1) as u32,
      step_stats.clone(),
      stop_requested.clone(),
    )
    .await?;
    segment_done.store(true, Ordering::Relaxed);
    let _ = progress_handle.await;
    let step_snapshot = step_stats.lock().await.clone();
    all_stats.merge(&step_snapshot);
    let step_result = build_step_result(step_started_at.elapsed().as_millis() as u64, concurrency, &step_snapshot);
    state
      .redis
      .next()
      .publish::<i64, _, _>(&progress_channel, json!({ "type": "step_complete", "data": step_result.clone() }).to_string())
      .await
      .cache_err()?;

    let step_error_rate = step_result.get("errorRate").and_then(|value| value.as_f64()).unwrap_or(0.0);
    let step_latency_p95 = step_result.get("latencyP95").and_then(|value| value.as_u64()).unwrap_or(0);
    step_results.push(step_result);
    if step_error_rate > error_threshold || step_latency_p95 > latency_threshold {
      break;
    }
    max_concurrency = concurrency;
    concurrency = concurrency.saturating_mul(2).min(500);
  }

  let final_concurrency = if max_concurrency > 0 {
    max_concurrency
  } else {
    step_results.first().and_then(|result| result.get("concurrency")).and_then(|value| value.as_u64()).unwrap_or(0) as u32
  };
  Ok((all_stats, step_results, final_concurrency, max_concurrency))
}

async fn record_http_request(
  client: &reqwest::Client,
  method: reqwest::Method,
  target_url: &str,
  stats: Arc<tokio::sync::Mutex<StressStats>>,
) {
  let start = Instant::now();
  match client.request(method, target_url).send().await {
    Ok(response) => {
      let latency = start.elapsed().as_millis() as u64;
      let mut stats = stats.lock().await;
      if response.status().as_u16() >= 200 && response.status().as_u16() < 400 {
        stats.record_success(latency);
      } else {
        stats.record_error(format!("http_{}", response.status().as_u16()), latency);
      }
    }
    Err(e) => {
      let latency = start.elapsed().as_millis() as u64;
      stats.lock().await.record_error(classify_error(&e), latency);
    }
  }
}

async fn record_bandwidth_request(
  client: &reqwest::Client,
  target_url: &str,
  stats: Arc<tokio::sync::Mutex<StressStats>>,
) {
  let start = Instant::now();
  match client.get(target_url).send().await {
    Ok(response) => match response.bytes().await {
      Ok(bytes) => {
        let time_ms = start.elapsed().as_millis().max(1) as u64;
        let bytes_len = bytes.len() as u64;
        let speed_mbps = (bytes_len as f64 * 8.0) / (time_ms as f64 / 1000.0) / 1_000_000.0;
        let mut stats = stats.lock().await;
        stats.record_success(time_ms);
        stats.record_bandwidth(BandwidthSample { bytes: bytes_len, time_ms, speed_mbps });
      }
      Err(e) => {
        let latency = start.elapsed().as_millis() as u64;
        stats.lock().await.record_error(classify_error(&e), latency);
      }
    },
    Err(e) => {
      let latency = start.elapsed().as_millis() as u64;
      stats.lock().await.record_error(classify_error(&e), latency);
    }
  }
}

async fn publish_terminal(state: &AppState, task_id: &str, status: &str, result: Value) -> AppResult<()> {
  let task_key = redis_keys::stress_task(task_id);
  let tenant_id: Option<i32> = state.redis.hget(&task_key, "tenantId").await.cache_err()?;
  state
    .redis
    .hset::<(), _, _>(
      &task_key,
      vec![
        ("status".to_string(), status.to_string()),
        ("result".to_string(), result.to_string()),
      ],
    )
    .await
    .cache_err()?;
  state
    .redis
    .expire::<(), _>(&task_key, redis_keys::TTL_STRESS_TASK as i64, None)
    .await
    .cache_err()?;
  state
    .redis
    .next()
    .publish::<i64, _, _>(
      &redis_keys::stress_progress_channel(task_id),
      json!({ "type": status, "data": result }).to_string(),
    )
    .await
    .cache_err()?;
  state
    .redis
    .decr::<i64, _>(redis_keys::stress_active_count())
    .await
    .cache_err()?;
  if let Some(tenant_id) = tenant_id {
    state.redis.srem::<(), _, _>(redis_keys::stress_tenant_tasks(tenant_id), task_id).await.cache_err()?;
  }
  Ok(())
}

fn build_progress(
  completed: u32,
  total: u32,
  elapsed_ms: u64,
  concurrency: u32,
  latencies: &[u64],
  success_count: u64,
  fail_count: u64,
) -> Value {
  let total_done = success_count + fail_count;
  let error_rate = if total_done > 0 { (fail_count as f64 / total_done as f64) * 100.0 } else { 0.0 };
  let rps = if elapsed_ms > 0 { (total_done as f64 / elapsed_ms as f64) * 1000.0 } else { 0.0 };
  let stats = latency_stats(latencies);
  json!({
    "type": "progress",
    "completed": completed,
    "total": total,
    "rps": round2(rps),
    "errorRate": round2(error_rate),
    "latencyAvg": stats.avg,
    "latencyP95": stats.p95,
    "concurrency": concurrency,
    "elapsedMs": elapsed_ms,
  })
}

fn build_result(
  proxy: &biz_proxy::Model,
  target_url: &str,
  mode: &str,
  elapsed_ms: u64,
  concurrency: u32,
  stress_stats: &StressStats,
) -> Value {
  let total_requests = stress_stats.success_count + stress_stats.fail_count;
  let error_rate = if total_requests > 0 { (stress_stats.fail_count as f64 / total_requests as f64) * 100.0 } else { 0.0 };
  let rps = if elapsed_ms > 0 { (total_requests as f64 / elapsed_ms as f64) * 1000.0 } else { 0.0 };
  let stats = latency_stats(&stress_stats.latencies);
  json!({
    "proxyId": proxy.id,
    "proxyName": &proxy.name,
    "proxyUrl": mask_proxy_url(&proxy.url),
    "targetUrl": target_url,
    "mode": mode,
    "durationMs": elapsed_ms,
    "concurrency": concurrency,
    "totalRequests": total_requests,
    "successCount": stress_stats.success_count,
    "failCount": stress_stats.fail_count,
    "errorRate": round2(error_rate),
    "latencyMin": stats.min,
    "latencyAvg": stats.avg,
    "latencyP50": stats.p50,
    "latencyP95": stats.p95,
    "latencyP99": stats.p99,
    "latencyMax": stats.max,
    "latencyStdDev": round2(stats.std_dev),
    "rps": round2(rps),
    "errorBreakdown": &stress_stats.error_breakdown,
  })
}

fn add_bandwidth_result(mut result: Value, stress_stats: &StressStats) -> Value {
  if stress_stats.bandwidth_samples.is_empty() { return result; }
  let total_bytes = stress_stats.bandwidth_samples.iter().map(|sample| sample.bytes).sum::<u64>();
  let total_time_ms = stress_stats.bandwidth_samples.iter().map(|sample| sample.time_ms).sum::<u64>();
  let speeds = stress_stats.bandwidth_samples.iter().map(|sample| sample.speed_mbps).collect::<Vec<_>>();
  let speed_sum = speeds.iter().sum::<f64>();
  let speed_avg = speed_sum / speeds.len() as f64;
  let speed_min = speeds.iter().copied().fold(f64::INFINITY, f64::min);
  let speed_max = speeds.iter().copied().fold(f64::NEG_INFINITY, f64::max);
  let variance = speeds.iter().map(|speed| {
    let diff = *speed - speed_avg;
    diff * diff
  }).sum::<f64>() / speeds.len() as f64;
  if let Some(obj) = result.as_object_mut() {
    obj.insert("bandwidth".to_string(), json!({
      "downloadBytes": total_bytes,
      "downloadTimeMs": total_time_ms,
      "speedBytesPerSec": if total_time_ms > 0 { ((total_bytes as f64 * 1000.0) / total_time_ms as f64).round() as u64 } else { 0 },
      "speedMbps": round2(speed_avg),
      "samples": speeds.len(),
      "speedMinMbps": round2(speed_min),
      "speedMaxMbps": round2(speed_max),
      "speedAvgMbps": round2(speed_avg),
      "speedStdDevMbps": round2(variance.sqrt()),
    }));
  }
  result
}

fn add_steps_result(mut result: Value, steps: Vec<Value>, max_concurrency: Option<u32>) -> Value {
  if let Some(obj) = result.as_object_mut() {
    obj.insert("steps".to_string(), Value::Array(steps));
    if let Some(max_concurrency) = max_concurrency {
      obj.insert("maxConcurrency".to_string(), json!(max_concurrency));
    }
  }
  result
}

fn build_step_result(elapsed_ms: u64, concurrency: u32, stress_stats: &StressStats) -> Value {
  build_result_like(elapsed_ms, concurrency, stress_stats)
}

fn build_result_like(elapsed_ms: u64, concurrency: u32, stress_stats: &StressStats) -> Value {
  let total_requests = stress_stats.success_count + stress_stats.fail_count;
  let error_rate = if total_requests > 0 { (stress_stats.fail_count as f64 / total_requests as f64) * 100.0 } else { 0.0 };
  let rps = if elapsed_ms > 0 { (total_requests as f64 / elapsed_ms as f64) * 1000.0 } else { 0.0 };
  let stats = latency_stats(&stress_stats.latencies);
  json!({
    "durationMs": elapsed_ms,
    "concurrency": concurrency,
    "totalRequests": total_requests,
    "successCount": stress_stats.success_count,
    "failCount": stress_stats.fail_count,
    "errorRate": round2(error_rate),
    "latencyMin": stats.min,
    "latencyAvg": stats.avg,
    "latencyP50": stats.p50,
    "latencyP95": stats.p95,
    "latencyP99": stats.p99,
    "latencyMax": stats.max,
    "latencyStdDev": round2(stats.std_dev),
    "rps": round2(rps),
    "errorBreakdown": &stress_stats.error_breakdown,
  })
}

struct LatencyStats {
  min: u64,
  avg: u64,
  p50: u64,
  p95: u64,
  p99: u64,
  max: u64,
  std_dev: f64,
}

fn latency_stats(latencies: &[u64]) -> LatencyStats {
  if latencies.is_empty() {
    return LatencyStats { min: 0, avg: 0, p50: 0, p95: 0, p99: 0, max: 0, std_dev: 0.0 };
  }
  let mut sorted = latencies.to_vec();
  sorted.sort_unstable();
  let count = sorted.len();
  let sum: u64 = sorted.iter().sum();
  let avg = sum / count as u64;
  let variance = sorted.iter().map(|latency| {
    let diff = *latency as f64 - avg as f64;
    diff * diff
  }).sum::<f64>() / count as f64;
  LatencyStats {
    min: sorted[0],
    avg,
    p50: sorted[percentile_index(count, 50)],
    p95: sorted[percentile_index(count, 95)],
    p99: sorted[percentile_index(count, 99)],
    max: sorted[count - 1],
    std_dev: variance.sqrt(),
  }
}

fn percentile_index(count: usize, percentile: usize) -> usize {
  let raw = (count * percentile) / 100;
  raw.saturating_sub(1).min(count.saturating_sub(1))
}

fn round2(value: f64) -> f64 {
  (value * 100.0).round() / 100.0
}

fn normalize_method(method: Option<&str>) -> String {
  let method = method.unwrap_or("HEAD").trim().to_uppercase();
  if matches!(method.as_str(), "GET" | "POST" | "HEAD" | "PUT" | "DELETE" | "OPTIONS") { method } else { "HEAD".to_string() }
}

fn normalize_mode(mode: Option<&str>) -> AppResult<String> {
  let mode = mode.unwrap_or("count").trim().to_string();
  if matches!(mode.as_str(), "count" | "duration" | "step" | "bandwidth" | "explore" | "socks_diag") {
    Ok(mode)
  } else {
    Err(AppError::Validation(format!("无效的压测模式: {mode}")))
  }
}

fn choose_target_url(mode: &str, body: &StressTestRequestBody) -> String {
  if mode == "bandwidth" {
    return body.bandwidth_url.clone().filter(|url| !url.trim().is_empty()).unwrap_or_else(|| "https://speed.cloudflare.com/__down?bytes=10485760".to_string());
  }
  body.target_url.clone().filter(|url| !url.trim().is_empty()).unwrap_or_else(|| "https://www.google.com".to_string())
}

fn choose_total(mode: &str, body: &StressTestRequestBody) -> u32 {
  match mode {
    "duration" => body.duration_sec.unwrap_or(15).clamp(1, 300).saturating_mul(body.concurrency.unwrap_or(50).clamp(1, 500)).min(100_000),
    "step" => 0,
    "bandwidth" => body.bandwidth_samples.unwrap_or(3).clamp(1, 20),
    "socks_diag" => body.socks_samples.unwrap_or(5).clamp(1, 20),
    "explore" => 0,
    _ => body.total_count.unwrap_or(200).clamp(1, 100_000),
  }
}

fn normalize_steps(steps: Option<Vec<u32>>) -> Vec<u32> {
  let mut normalized = steps
    .unwrap_or_else(|| vec![10, 25, 50, 100])
    .into_iter()
    .filter(|step| *step > 0)
    .map(|step| step.clamp(1, 500))
    .collect::<Vec<_>>();
  if normalized.is_empty() {
    normalized = vec![10, 25, 50, 100];
  }
  normalized
}

fn validate_socks_diag_proxy(proxy_url: &str) -> AppResult<()> {
  let parsed = url::Url::parse(proxy_url).map_err(|e| AppError::Validation(format!("无效代理 URL: {e}")))?;
  let scheme = parsed.scheme().to_ascii_lowercase();
  if scheme == "socks5" || scheme == "socks5h" {
    Ok(())
  } else {
    Err(AppError::Validation(format!(
      "SOCKS 诊断仅支持 SOCKS5/SOCKS5h 代理（握手拆分/DNS 模式/认证均为 SOCKS5 协议特有），当前协议: {scheme}"
    )))
  }
}

fn classify_error(err: &reqwest::Error) -> String {
  let msg = err.to_string();
  if msg.contains("timeout") { "timeout" }
  else if msg.contains("dns") || msg.contains("resolve") { "dns_error" }
  else if msg.contains("tls") || msg.contains("certificate") { "tls_error" }
  else if msg.contains("connection refused") { "conn_refused" }
  else if msg.contains("reset") { "conn_reset" }
  else { "other" }
  .to_string()
}

fn mask_proxy_url(raw_url: &str) -> String {
  match url::Url::parse(raw_url) {
    Ok(mut parsed) => {
      if !parsed.username().is_empty() {
        let _ = parsed.set_username("***");
        let _ = parsed.set_password(Some("***"));
      }
      parsed.to_string()
    }
    Err(_) => raw_url.to_string(),
  }
}
