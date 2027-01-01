// 代理健康检查、质量检测与健康/传输配置管理
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

use fred::prelude::*;
use sea_orm::*;

use qadmin_core::error::{AppError, AppResult, IntoCacheError, IntoDatabaseError};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;
use qadmin_mod_base_tenant::tenant_context;

use crate::entities::{biz_proxy, biz_proxy_config};
use crate::proxy_dto::*;
use crate::proxy_pool_core::mask_proxy_url;
use crate::proxy_service::{ProxyService, config_filter, tenant_filter};
use crate::redis_keys;

const HEALTH_CHECK_URL: &str = "https://www.google.com";
const HEALTH_CHECK_TIMEOUT: Duration = Duration::from_secs(10);
const HEALTH_CONFIG_KEY: &str = "health_check";
const TRANSPORT_CONFIG_KEY: &str = "transport";

impl ProxyService {
  // ========== 健康检查 ==========

  pub async fn check_proxy_by_id(state: &AppState, id: i32) -> AppResult<HealthCheckResult> {
    let proxy = Self::find_by_id(state, id).await?;
    let result = Self::do_health_check(&proxy.url).await;

    // 更新数据库健康状态
    let now = time_utils::now_utc();
    let current_failures = proxy.health_check_failures;
    let mut active: biz_proxy::ActiveModel = proxy.into();
    if result.healthy {
      active.is_healthy = Set(1);
      active.health_check_failures = Set(0);
    } else {
      let new_failures = current_failures + 1;
      active.health_check_failures = Set(new_failures);
      if new_failures >= 3 {
        active.is_healthy = Set(0);
      }
    }
    active.last_health_check = Set(Some(now));
    active.update_time = Set(now);
    active.update(&state.db_admin).await.db_err()?;

    // 记录到 Redis
    Self::record_health_check(state, id, &result).await?;

    Ok(result)
  }

  pub async fn check_all_proxies(state: &AppState) -> AppResult<()> {
    // 获取所有启用的代理
    let proxies = biz_proxy::Entity::find()
      .filter(tenant_filter(biz_proxy::Column::TenantId))
      .filter(biz_proxy::Column::Status.eq(1_i8))
      .all(&state.db_admin)
      .await
      .db_err()?;

    if proxies.is_empty() {
      return Ok(());
    }

    tracing::info!("开始健康检查，共 {} 个代理", proxies.len());

    // 并发检查（最多 10 个并发）
    let semaphore = std::sync::Arc::new(tokio::sync::Semaphore::new(10));
    let state_clone = state.clone();
    let mut handles = vec![];

    for proxy in proxies {
      let sem = semaphore.clone();
      let st = state_clone.clone();
      handles.push(tokio::spawn(async move {
        let _permit = sem.acquire().await;
        let result = Self::do_health_check(&proxy.url).await;

        // 更新数据库
        let now = time_utils::now_utc();
        let mut active: biz_proxy::ActiveModel = proxy.clone().into();
        if result.healthy {
          active.is_healthy = Set(1);
          active.health_check_failures = Set(0);
        } else {
          let new_failures = proxy.health_check_failures + 1;
          active.health_check_failures = Set(new_failures);
          if new_failures >= 3 {
            active.is_healthy = Set(0);
          }
        }
        active.last_health_check = Set(Some(now));
        active.update_time = Set(now);
        let _ = active.update(&st.db_admin).await;

        // 记录历史
        let _ = Self::record_health_check(&st, proxy.id, &result).await;

        result.healthy
      }));
    }

    let mut healthy_count = 0;
    let mut total = 0;
    for handle in handles {
      total += 1;
      if let Ok(is_healthy) = handle.await {
        if is_healthy {
          healthy_count += 1;
        }
      }
    }

    tracing::info!(
      "健康检查完成: 健康 {healthy_count}, 不健康 {}",
      total - healthy_count
    );
    Ok(())
  }

  pub async fn do_health_check(proxy_url: &str) -> HealthCheckResult {
    let masked_proxy = mask_proxy_url(proxy_url);
    let request_ctx = HealthCheckRequest {
      url: HEALTH_CHECK_URL.to_string(),
      method: "HEAD".to_string(),
      proxy: masked_proxy,
    };

    let proxy = match reqwest::Proxy::all(proxy_url) {
      Ok(p) => p,
      Err(e) => {
        return HealthCheckResult {
          healthy: false,
          latency_ms: 0,
          status_code: None,
          error: Some(format!("无效代理 URL: {e}")),
          request: Some(request_ctx),
        };
      }
    };
    let client = match reqwest::Client::builder()
      .proxy(proxy)
      .timeout(HEALTH_CHECK_TIMEOUT)
      .build()
    {
      Ok(c) => c,
      Err(e) => {
        return HealthCheckResult {
          healthy: false,
          latency_ms: 0,
          status_code: None,
          error: Some(format!("创建 HTTP 客户端失败: {e}")),
          request: Some(request_ctx),
        };
      }
    };

    let start = Instant::now();
    match client.head(HEALTH_CHECK_URL).send().await {
      Ok(resp) => {
        let latency_ms = start.elapsed().as_millis() as u64;
        let status = resp.status().as_u16();
        let healthy = status >= 200 && status < 400;
        HealthCheckResult {
          healthy,
          latency_ms,
          status_code: Some(status),
          error: None,
          request: Some(request_ctx),
        }
      }
      Err(e) => {
        let latency_ms = start.elapsed().as_millis() as u64;
        HealthCheckResult {
          healthy: false,
          latency_ms,
          status_code: None,
          error: Some(e.to_string()),
          request: Some(request_ctx),
        }
      }
    }
  }

  // 批量检查 URL（不需要先创建代理）
  pub async fn check_urls(urls: Vec<String>) -> AppResult<BatchCheckUrlsResult> {
    let truncated = urls.len() > 100;
    let check_urls: Vec<String> = urls.iter().take(100).cloned().collect();
    let total = urls.len();
    let checked = check_urls.len();

    if check_urls.is_empty() {
      return Ok(BatchCheckUrlsResult {
        results: vec![],
        truncated: false,
        total: 0,
        checked: 0,
      });
    }

    let semaphore = std::sync::Arc::new(tokio::sync::Semaphore::new(10));
    let mut handles = vec![];

    for url in check_urls {
      let sem = semaphore.clone();
      handles.push(tokio::spawn(async move {
        let _permit = sem.acquire().await;
        let proxy = match reqwest::Proxy::all(&url).or_else(|_| reqwest::Proxy::http(&url)) {
          Ok(p) => p,
          Err(e) => {
            return BatchCheckUrlResult {
              url,
              healthy: false,
              latency_ms: 0,
              error: Some(format!("无效的代理 URL: {e}")),
            };
          }
        };
        let client = reqwest::Client::builder()
          .proxy(proxy)
          .timeout(HEALTH_CHECK_TIMEOUT)
          .build();

        match client {
          Ok(c) => {
            let start = Instant::now();
            match c.head(HEALTH_CHECK_URL).send().await {
              Ok(resp) => {
                let latency_ms = start.elapsed().as_millis() as u64;
                let status = resp.status().as_u16();
                let healthy = status >= 200 && status < 400;
                BatchCheckUrlResult {
                  url,
                  healthy,
                  latency_ms,
                  error: None,
                }
              }
              Err(e) => {
                let latency_ms = start.elapsed().as_millis() as u64;
                BatchCheckUrlResult {
                  url,
                  healthy: false,
                  latency_ms,
                  error: Some(e.to_string()),
                }
              }
            }
          }
          Err(e) => BatchCheckUrlResult {
            url,
            healthy: false,
            latency_ms: 0,
            error: Some(e.to_string()),
          },
        }
      }));
    }

    let mut results = vec![];
    for handle in handles {
      if let Ok(r) = handle.await {
        results.push(r);
      }
    }

    Ok(BatchCheckUrlsResult {
      results,
      truncated,
      total,
      checked,
    })
  }

  // 记录健康检查历史到 Redis
  async fn record_health_check(
    state: &AppState,
    proxy_id: i32,
    result: &HealthCheckResult,
  ) -> AppResult<()> {
    let key = redis_keys::health_history(proxy_id);
    let entry = HealthHistoryEntry {
      time: chrono::Utc::now().to_rfc3339(),
      healthy: result.healthy,
      latency_ms: result.latency_ms,
      status_code: result.status_code,
      error: result.error.clone(),
      request: result.request.clone(),
    };
    let json = serde_json::to_string(&entry).unwrap_or_default();

    state
      .redis
      .lpush::<(), _, _>(&key, json)
      .await
      .cache_err()?;
    state
      .redis
      .ltrim::<(), _>(&key, 0, redis_keys::MAX_HEALTH_HISTORY - 1)
      .await
      .cache_err()?;
    state
      .redis
      .expire::<(), _>(&key, redis_keys::TTL_HEALTH_HISTORY as i64, None)
      .await
      .cache_err()?;

    Ok(())
  }

  pub async fn get_health_history(
    state: &AppState,
    proxy_id: i32,
  ) -> AppResult<Vec<HealthHistoryEntry>> {
    Self::find_by_id(state, proxy_id).await?;
    let key = redis_keys::health_history(proxy_id);
    let list: Vec<String> = state.redis.lrange(&key, 0, -1).await.cache_err()?;
    let entries = list
      .into_iter()
      .filter_map(|s| serde_json::from_str::<HealthHistoryEntry>(&s).ok())
      .collect();
    Ok(entries)
  }

  pub async fn clear_health_history(state: &AppState, proxy_id: i32) -> AppResult<()> {
    Self::find_by_id(state, proxy_id).await?;
    let key = redis_keys::health_history(proxy_id);
    state.redis.del::<(), _>(&key).await.cache_err()?;
    Ok(())
  }

  // ========== 质量检测 ==========

  pub async fn check_proxy_quality(
    state: &AppState,
    proxy_id: i32,
  ) -> AppResult<QualityCheckResult> {
    let proxy = Self::find_by_id(state, proxy_id).await?;
    tracing::info!("开始质量检测: 代理 {proxy_id} ({})", proxy.name);

    let proxy_url = proxy.url.clone();
    let mut exit_ip = String::new();
    let mut exit_region = String::new();
    let mut base_latency_ms: u64 = 0;
    let mut items = vec![];

    // 1. 基础连通性检测
    match check_base_connectivity(&proxy_url).await {
      Ok((item, ip, region, latency)) => {
        exit_ip = ip;
        exit_region = region;
        base_latency_ms = latency;
        items.push(item);
      }
      Err(e) => {
        items.push(QualityCheckItem {
          target: "base_connectivity".to_string(),
          status: "fail".to_string(),
          http_status: None,
          latency_ms: 0,
          message: e.to_string(),
        });
      }
    }

    // 2-5. 并行检测上游
    let proxy_url_clone = proxy_url.clone();
    let (openai, anthropic, gemini, codex) = tokio::join!(
      check_upstream(
        &proxy_url_clone,
        "openai",
        "https://api.openai.com/v1/models",
        "GET",
        &[200, 401]
      ),
      check_upstream(
        &proxy_url_clone,
        "anthropic",
        "https://api.anthropic.com/v1/messages",
        "GET",
        &[401, 405, 400]
      ),
      check_upstream(
        &proxy_url_clone,
        "gemini",
        "https://generativelanguage.googleapis.com/$discovery/rest",
        "GET",
        &[200]
      ),
      check_upstream_post(
        &proxy_url_clone,
        "codex",
        "https://codex.openai.com/v1/responses",
        &[401]
      ),
    );
    items.push(openai);
    items.push(anthropic);
    items.push(gemini);
    items.push(codex);

    // 计分
    let mut score: i32 = 100;
    for item in &items {
      match item.status.as_str() {
        "warn" => score -= 10,
        "fail" => score -= 22,
        _ => {}
      }
    }
    score = std::cmp::max(score, 0);

    let grade = if score >= 90 {
      "A"
    } else if score >= 75 {
      "B"
    } else if score >= 60 {
      "C"
    } else if score >= 40 {
      "D"
    } else {
      "F"
    };

    let pass_count = items.iter().filter(|i| i.status == "pass").count();
    let warn_count = items.iter().filter(|i| i.status == "warn").count();
    let fail_count = items.iter().filter(|i| i.status == "fail").count();

    tracing::info!(
      "质量检测完成 {}: {}({score}分) pass={pass_count} warn={warn_count} fail={fail_count}",
      proxy.name,
      grade
    );

    let checked_at = SystemTime::now()
      .duration_since(UNIX_EPOCH)
      .unwrap_or_default()
      .as_millis() as u64;

    Ok(QualityCheckResult {
      proxy_id,
      score,
      grade: grade.to_string(),
      summary: format!("通过 {pass_count} 项，告警 {warn_count} 项，失败 {fail_count} 项"),
      exit_ip,
      exit_region,
      base_latency_ms,
      checked_at,
      items,
    })
  }

  // ========== 健康检查配置 ==========

  pub async fn get_config(state: &AppState) -> AppResult<HealthCheckConfig> {
    let row = biz_proxy_config::Entity::find()
      .filter(config_filter())
      .filter(biz_proxy_config::Column::ConfigKey.eq(HEALTH_CONFIG_KEY))
      .one(&state.db_admin)
      .await
      .db_err()?;

    match row {
      Some(r) => {
        if let Some(ref json_val) = r.config_json {
          let config: HealthCheckConfig =
            serde_json::from_value(json_val.clone()).unwrap_or_default();
          Ok(config)
        } else {
          Ok(HealthCheckConfig::default())
        }
      }
      None => Ok(HealthCheckConfig::default()),
    }
  }

  pub async fn update_config(
    state: &AppState,
    body: UpdateHealthCheckConfigBody,
  ) -> AppResult<HealthCheckConfig> {
    let mut config = Self::get_config(state).await?;
    if let Some(cron_enabled) = body.cron_enabled {
      config.cron_enabled = cron_enabled;
    }

    let config_json = serde_json::to_value(&config).unwrap_or_default();
    let now = time_utils::now_utc();

    let existing = biz_proxy_config::Entity::find()
      .filter(config_filter())
      .filter(biz_proxy_config::Column::ConfigKey.eq(HEALTH_CONFIG_KEY))
      .one(&state.db_admin)
      .await
      .db_err()?;

    match existing {
      Some(row) => {
        let mut active: biz_proxy_config::ActiveModel = row.into();
        active.config_json = Set(Some(config_json.clone()));
        active.update_time = Set(now);
        active.update(&state.db_admin).await.db_err()?;
      }
      None => {
        let model = biz_proxy_config::ActiveModel {
          tenant_id: Set(tenant_context::tenant_for_insert()),
          config_key: Set(HEALTH_CONFIG_KEY.to_string()),
          config_value: Set(None),
          description: Set(Some("健康检查配置".to_string())),
          config_json: Set(Some(config_json)),
          create_time: Set(now),
          update_time: Set(now),
              ..Default::default()
        };
        biz_proxy_config::Entity::insert(model)
          .exec(&state.db_admin)
          .await
          .db_err()?;
      }
    }

    tracing::info!("健康检查配置已更新: {:?}", config);
    Ok(config)
  }

  pub async fn get_transport_config_value(state: &AppState) -> AppResult<serde_json::Value> {
    let row = biz_proxy_config::Entity::find()
      .filter(config_filter())
      .filter(biz_proxy_config::Column::ConfigKey.eq(TRANSPORT_CONFIG_KEY))
      .one(&state.db_admin)
      .await
      .db_err()?;

    Ok(row.and_then(|r| r.config_json).unwrap_or_else(|| serde_json::json!({})))
  }

}

fn build_proxy_client(proxy_url: &str) -> Result<reqwest::Client, AppError> {
  reqwest::Client::builder()
    .proxy(
      reqwest::Proxy::all(proxy_url)
        .map_err(|e| AppError::Internal(format!("无效代理 URL: {e}")))?,
    )
    .timeout(HEALTH_CHECK_TIMEOUT)
    .build()
    .map_err(|e| AppError::Internal(format!("创建 HTTP 客户端失败: {e}")))
}

// 基础连通性检测（获取出口 IP）
async fn check_base_connectivity(
  proxy_url: &str,
) -> Result<(QualityCheckItem, String, String, u64), AppError> {
  let client = build_proxy_client(proxy_url)?;
  let start = Instant::now();

  // 先尝试 ip-api.com
  match client
    .get("http://ip-api.com/json/?fields=query,country,regionName")
    .timeout(Duration::from_secs(8))
    .send()
    .await
  {
    Ok(resp) if resp.status() == 200 => {
      let latency = start.elapsed().as_millis() as u64;
      if let Ok(data) = resp.json::<serde_json::Value>().await {
        let ip = data["query"].as_str().unwrap_or("").to_string();
        let country = data["country"].as_str().unwrap_or("");
        let region = data["regionName"].as_str().unwrap_or("");
        let region_str = [country, region]
          .iter()
          .filter(|s| !s.is_empty())
          .copied()
          .collect::<Vec<_>>()
          .join(" / ");
        return Ok((
          QualityCheckItem {
            target: "base_connectivity".to_string(),
            status: "pass".to_string(),
            http_status: Some(200),
            latency_ms: latency,
            message: format!("出口 IP: {ip}"),
          },
          ip,
          region_str,
          latency,
        ));
      }
    }
    _ => {}
  }

  // fallback httpbin
  let start2 = Instant::now();
  let resp2 = client
    .get("https://httpbin.org/ip")
    .timeout(Duration::from_secs(8))
    .send()
    .await
    .map_err(|e| AppError::Internal(e.to_string()))?;
  let latency2 = start2.elapsed().as_millis() as u64;

  let status2 = resp2.status().as_u16();
  if status2 == 200 {
    if let Ok(data) = resp2.json::<serde_json::Value>().await {
      let ip = data["origin"].as_str().unwrap_or("").to_string();
      return Ok((
        QualityCheckItem {
          target: "base_connectivity".to_string(),
          status: "pass".to_string(),
          http_status: Some(200),
          latency_ms: latency2,
          message: format!("出口 IP: {ip} (httpbin)"),
        },
        ip,
        String::new(),
        latency2,
      ));
    }
  }

  Ok((
    QualityCheckItem {
      target: "base_connectivity".to_string(),
      status: "fail".to_string(),
      http_status: Some(status2),
      latency_ms: latency2,
      message: "无法获取出口 IP".to_string(),
    },
    String::new(),
    String::new(),
    latency2,
  ))
}

async fn check_upstream(
  proxy_url: &str,
  target: &str,
  url: &str,
  _method: &str,
  allowed: &[u16],
) -> QualityCheckItem {
  let client = match build_proxy_client(proxy_url) {
    Ok(c) => c,
    Err(e) => {
      return QualityCheckItem {
        target: target.to_string(),
        status: "fail".to_string(),
        http_status: None,
        latency_ms: 0,
        message: e.to_string(),
      };
    }
  };

  let start = Instant::now();
  match client
    .get(url)
    .timeout(Duration::from_secs(10))
    .send()
    .await
  {
    Ok(resp) => {
      let latency_ms = start.elapsed().as_millis() as u64;
      let status = resp.status().as_u16();
      judge_upstream(target, status, latency_ms, allowed)
    }
    Err(e) => QualityCheckItem {
      target: target.to_string(),
      status: "fail".to_string(),
      http_status: None,
      latency_ms: start.elapsed().as_millis() as u64,
      message: e.to_string().chars().take(200).collect(),
    },
  }
}

async fn check_upstream_post(
  proxy_url: &str,
  target: &str,
  url: &str,
  allowed: &[u16],
) -> QualityCheckItem {
  let client = match build_proxy_client(proxy_url) {
    Ok(c) => c,
    Err(e) => {
      return QualityCheckItem {
        target: target.to_string(),
        status: "fail".to_string(),
        http_status: None,
        latency_ms: 0,
        message: e.to_string(),
      };
    }
  };

  let start = Instant::now();
  match client
    .post(url)
    .header("content-type", "application/json")
    .body("{}")
    .timeout(Duration::from_secs(10))
    .send()
    .await
  {
    Ok(resp) => {
      let latency_ms = start.elapsed().as_millis() as u64;
      let status = resp.status().as_u16();
      judge_upstream(target, status, latency_ms, allowed)
    }
    Err(e) => QualityCheckItem {
      target: target.to_string(),
      status: "fail".to_string(),
      http_status: None,
      latency_ms: start.elapsed().as_millis() as u64,
      message: e.to_string().chars().take(200).collect(),
    },
  }
}

fn judge_upstream(
  target: &str,
  http_status: u16,
  latency_ms: u64,
  allowed: &[u16],
) -> QualityCheckItem {
  if http_status == 403 {
    return QualityCheckItem {
      target: target.to_string(),
      status: "fail".to_string(),
      http_status: Some(http_status),
      latency_ms,
      message: "IP 被封禁".to_string(),
    };
  }
  if http_status == 429 {
    return QualityCheckItem {
      target: target.to_string(),
      status: "warn".to_string(),
      http_status: Some(http_status),
      latency_ms,
      message: "被限流 (429)".to_string(),
    };
  }
  if allowed.contains(&http_status) {
    let status = if http_status >= 200 && http_status < 300 {
      "pass"
    } else {
      "warn"
    };
    let message = if status == "pass" {
      "正常".to_string()
    } else {
      format!("可达 ({http_status})")
    };
    return QualityCheckItem {
      target: target.to_string(),
      status: status.to_string(),
      http_status: Some(http_status),
      latency_ms,
      message,
    };
  }
  QualityCheckItem {
    target: target.to_string(),
    status: "fail".to_string(),
    http_status: Some(http_status),
    latency_ms,
    message: format!("非预期状态码 {http_status}"),
  }
}
