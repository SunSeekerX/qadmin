// 代理池模块 Service
// 对标 NestJS: server/src/modules_biz/proxy_pool/proxy_pool.service.ts
//            + server/src/modules_biz/proxy_pool/proxy_health.service.ts

use std::collections::HashMap;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

use fred::prelude::*;
use sea_orm::*;

use qadmin_core::error::{AppError, AppResult, IntoCacheError, IntoDatabaseError};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;
use qadmin_mod_base_tenant::tenant_context;

use crate::entities::{biz_proxy, biz_proxy_config, biz_proxy_group, biz_proxy_group_rel, biz_tls_fingerprint_profile};
use crate::proxy_dto::*;
use crate::redis_keys;

const HEALTH_CHECK_URL: &str = "https://www.google.com";
const HEALTH_CHECK_TIMEOUT: Duration = Duration::from_secs(10);
const HEALTH_CONFIG_KEY: &str = "health_check";
const TRANSPORT_CONFIG_KEY: &str = "transport";

pub struct ProxyService;

pub(crate) fn tenant_filter<C: ColumnTrait>(column: C) -> Condition {
  match tenant_context::tenant_filter_id() {
    Some(tid) => Condition::all().add(column.eq(tid)),
    None => Condition::all(),
  }
}

pub(crate) fn tls_read_filter() -> Condition {
  match tenant_context::tenant_filter_id() {
    Some(tid) => Condition::any()
      .add(biz_tls_fingerprint_profile::Column::TenantId.eq(tid))
      .add(Condition::all().add(biz_tls_fingerprint_profile::Column::TenantId.eq(0)).add(biz_tls_fingerprint_profile::Column::IsBuiltin.eq(1_i8))),
    None => Condition::all(),
  }
}

pub(crate) fn config_filter() -> Condition {
  Condition::all().add(biz_proxy_config::Column::TenantId.eq(tenant_context::tenant_for_insert()))
}

#[cfg(test)]
mod tenant_config_tests {
  use super::*;

  #[tokio::test]
  async fn config_owner_is_unique_in_both_modes() {
    tenant_context::run_with_tenant(7, async {
      let sql = biz_proxy_config::Entity::find().filter(config_filter())
        .filter(biz_proxy_config::Column::ConfigKey.eq("transport"))
        .build(DbBackend::MySql).to_string();
      let owner = if tenant_context::is_enabled() { 7 } else { 0 };
      assert!(sql.contains(&format!("`tenant_id` = {owner}")), "{sql}");
      assert!(sql.contains("`config_key` = 'transport'"), "{sql}");
    }).await;
  }
}

pub(crate) async fn validate_transport_profile(state: &AppState, value: Option<&serde_json::Value>) -> AppResult<()> {
  if let Some(id) = value.and_then(|v| v.get("tlsFingerprintProfileId")).and_then(|v| v.as_i64()).filter(|id| *id > 0) {
    let profile = biz_tls_fingerprint_profile::Entity::find()
      .filter(biz_tls_fingerprint_profile::Column::Id.eq(id))
      .filter(tls_read_filter())
      .one(&state.db_admin).await.db_err()?;
    if profile.is_none() { return Err(qadmin_core::i18n::biz("NOT_FOUND", None)); }
  }
  Ok(())
}

impl ProxyService {
  // ========== 初始化 ==========

  pub async fn get_init_data(state: &AppState) -> AppResult<InitDataResult> {
    let proxies = biz_proxy::Entity::find()
      .filter(tenant_filter(biz_proxy::Column::TenantId))
      .order_by_desc(biz_proxy::Column::Id)
      .all(&state.db_admin)
      .await
      .db_err()?;

    let groups = biz_proxy_group::Entity::find()
      .filter(tenant_filter(biz_proxy_group::Column::TenantId))
      .order_by_asc(biz_proxy_group::Column::Sort)
      .order_by_asc(biz_proxy_group::Column::Id)
      .all(&state.db_admin)
      .await
      .db_err()?;

    let rels = biz_proxy_group_rel::Entity::find()
      .filter(tenant_filter(biz_proxy_group_rel::Column::TenantId))
      .all(&state.db_admin)
      .await
      .db_err()?;

    let mut proxy_groups: HashMap<String, Vec<i32>> = HashMap::new();
    for rel in &rels {
      proxy_groups
        .entry(rel.proxy_id.to_string())
        .or_default()
        .push(rel.group_id);
    }

    let config = Self::get_config(state).await?;
    let transport_config = Self::get_transport_config_value(state).await?;

    let total = proxies.len();
    Ok(InitDataResult {
      proxies: ProxiesData {
        rows: proxies,
        total,
      },
      groups: GroupsData { rows: groups },
      proxy_groups,
      health_check_config: config,
      transport_config,
    })
  }

  // ========== 代理 CRUD ==========

  pub async fn find_all(
    state: &AppState,
    query: &QueryProxyParams,
  ) -> AppResult<(Vec<biz_proxy::Model>, u64)> {
    let mut select = biz_proxy::Entity::find().filter(tenant_filter(biz_proxy::Column::TenantId));

    if let Some(ref name) = query.name {
      select = select.filter(biz_proxy::Column::Name.contains(name));
    }
    if let Some(status) = query.status {
      select = select.filter(biz_proxy::Column::Status.eq(status));
    }
    if let Some(is_healthy) = query.is_healthy {
      select = select.filter(biz_proxy::Column::IsHealthy.eq(is_healthy));
    }

    // 分组过滤：通过关联表 JOIN
    if let Some(group_id) = query.group_id {
      let proxy_ids: Vec<i32> = biz_proxy_group_rel::Entity::find()
        .filter(tenant_filter(biz_proxy_group_rel::Column::TenantId))
        .filter(biz_proxy_group_rel::Column::GroupId.eq(group_id))
        .all(&state.db_admin)
        .await
        .db_err()?
        .into_iter()
        .map(|r| r.proxy_id)
        .collect();

      if proxy_ids.is_empty() {
        return Ok((vec![], 0));
      }
      select = select.filter(biz_proxy::Column::Id.is_in(proxy_ids));
    }

    let total = select.clone().count(&state.db_admin).await.db_err()?;
    let rows = select
      .order_by_desc(biz_proxy::Column::Id)
      .offset(Some(query.pagination.offset()))
      .limit(Some(query.pagination.limit()))
      .all(&state.db_admin)
      .await
      .db_err()?;

    Ok((rows, total))
  }

  pub async fn find_by_id(state: &AppState, id: i32) -> AppResult<biz_proxy::Model> {
    biz_proxy::Entity::find_by_id(id)
      .filter(tenant_filter(biz_proxy::Column::TenantId))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| qadmin_core::i18n::biz("NOT_FOUND", None))
  }

  pub async fn create(
    state: &AppState,
    body: CreateProxyBody,
    create_by: &str,
  ) -> AppResult<biz_proxy::Model> {
    if let Some(id) = body.backup_proxy_id.flatten().filter(|id| *id > 0) { Self::find_by_id(state, id).await?; }
    validate_transport_profile(state, body.transport_config.as_ref().and_then(Option::as_ref)).await?;
    let now = time_utils::now_utc();
    let tier = body.tier.unwrap_or(3);
    let base_weight = body.base_weight.unwrap_or(match tier {
      1 => 100,
      2 => 60,
      _ => 30,
    });
    let mut model = biz_proxy::ActiveModel {
      tenant_id: Set(tenant_context::tenant_for_insert()),
      name: Set(body.name),
      url: Set(body.url),
      status: Set(1), // ENABLED
      is_healthy: Set(0),
      health_check_failures: Set(0),
      total_requests: Set(0),
      success_requests: Set(0),
      avg_latency_ms: Set(0),
      base_weight: Set(base_weight),
      tier: Set(tier),
      soft_concurrency_limit: Set(0),
      hard_concurrency_limit: Set(0),
      last_capacity_probe: Set(None),
      transport_config: Set(sanitize_transport_config(body.transport_config.flatten())),
      create_by: Set(Some(create_by.to_string())),
      update_by: Set(Some(create_by.to_string())),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(body.remark.or(Some(String::new()))),
      ..Default::default()
    };
    // 到期回退（[人工决策-2026-06-14] 对齐 NestJS create + normalizeExpiryParams；未提供的列保持 NotSet 走 DB 默认值）
    apply_expiry_params(
      &mut model,
      body.expires_at,
      body.fallback_mode,
      body.backup_proxy_id,
      body.expiry_warn_days,
    );
    let result = biz_proxy::Entity::insert(model)
      .exec(&state.db_admin)
      .await
      .db_err()?;

    Self::find_by_id(state, result.last_insert_id).await
  }

  pub async fn create_many(
    state: &AppState,
    items: Vec<BatchCreateItem>,
    create_by: &str,
  ) -> AppResult<BatchCreateResult> {
    if items.is_empty() {
      return Ok(BatchCreateResult {
        message: "无数据".to_string(),
        created: 0,
        failed: 0,
        created_ids: vec![],
        errors: vec![],
      });
    }

    let mut valid_items = vec![];
    let mut errors = vec![];

    for (i, item) in items.iter().enumerate() {
      let url = item.url.trim();
      if url.is_empty() {
        errors.push(BatchCreateError {
          index: i,
          url: item.url.clone(),
          reason: "URL 为空".to_string(),
        });
      } else if !is_valid_proxy_url(url) {
        errors.push(BatchCreateError {
          index: i,
          url: url.to_string(),
          reason: "URL 格式错误，需要 protocol://host:port".to_string(),
        });
      } else {
        valid_items.push((item.name.clone(), url.to_string()));
      }
    }

    if valid_items.is_empty() {
      let msg = format!("失败 {} 个", errors.len());
      return Ok(BatchCreateResult {
        message: msg,
        created: 0,
        failed: errors.len(),
        created_ids: vec![],
        errors,
      });
    }

    let now = time_utils::now_utc();
    let mut created_ids = vec![];

    for (name, url) in &valid_items {
      let model = biz_proxy::ActiveModel {
        tenant_id: Set(tenant_context::tenant_for_insert()),
        name: Set(name.clone()),
        url: Set(url.clone()),
        status: Set(1),
        is_healthy: Set(0),
        health_check_failures: Set(0),
        total_requests: Set(0),
        success_requests: Set(0),
        avg_latency_ms: Set(0),
        transport_config: Set(None),
        create_by: Set(Some(create_by.to_string())),
        update_by: Set(Some(create_by.to_string())),
        create_time: Set(now),
        update_time: Set(now),
          ..Default::default()
      };
      let result = biz_proxy::Entity::insert(model)
        .exec(&state.db_admin)
        .await
        .db_err()?;
      created_ids.push(result.last_insert_id);
    }

    let created = created_ids.len();
    let failed = errors.len();
    let msg = if failed > 0 {
      format!("已创建 {created} 个，失败 {failed} 个")
    } else {
      format!("已创建 {created} 个代理")
    };

    Ok(BatchCreateResult {
      message: msg,
      created,
      failed,
      created_ids,
      errors,
    })
  }

  pub async fn update(
    state: &AppState,
    id: i32,
    body: UpdateProxyBody,
    update_by: &str,
  ) -> AppResult<()> {
    let proxy = Self::find_by_id(state, id).await?;
    if let Some(id) = body.backup_proxy_id.flatten().filter(|id| *id > 0) { Self::find_by_id(state, id).await?; }
    validate_transport_profile(state, body.transport_config.as_ref().and_then(Option::as_ref)).await?;

    let now = time_utils::now_utc();
    let mut active: biz_proxy::ActiveModel = proxy.into();
    if let Some(name) = body.name {
      active.name = Set(name);
    }
    if let Some(url) = body.url {
      active.url = Set(url);
    }
    if let Some(status) = body.status {
      active.status = Set(status);
    }
    if let Some(remark) = body.remark {
      active.remark = Set(Some(remark));
    }
    if let Some(base_weight) = body.base_weight {
      active.base_weight = Set(base_weight);
    }
    if let Some(tier) = body.tier {
      active.tier = Set(tier);
    }
    if let Some(transport_config) = body.transport_config {
      active.transport_config = Set(sanitize_transport_config(transport_config));
    }
    // 到期回退（[人工决策-2026-06-14] 对齐 NestJS update + normalizeExpiryParams；expires_at/backup_proxy_id 置 null 表清除）
    apply_expiry_params(
      &mut active,
      body.expires_at,
      body.fallback_mode,
      body.backup_proxy_id,
      body.expiry_warn_days,
    );
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);

    active.update(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn delete(state: &AppState, id: i32) -> AppResult<()> {
    Self::find_by_id(state, id).await?;
    // 先删除关联关系
    biz_proxy_group_rel::Entity::delete_many()
      .filter(tenant_filter(biz_proxy_group_rel::Column::TenantId))
      .filter(biz_proxy_group_rel::Column::ProxyId.eq(id))
      .exec(&state.db_admin)
      .await
      .db_err()?;

    biz_proxy::Entity::delete_many()
      .filter(biz_proxy::Column::Id.eq(id))
      .filter(tenant_filter(biz_proxy::Column::TenantId))
      .exec(&state.db_admin)
      .await
      .db_err()?;

    Ok(())
  }

  pub async fn delete_many(state: &AppState, ids: Vec<i32>) -> AppResult<()> {
    if ids.is_empty() {
      return Ok(());
    }

    let unique: std::collections::HashSet<_> = ids.iter().copied().collect();
    let owned = biz_proxy::Entity::find()
      .filter(biz_proxy::Column::Id.is_in(ids.clone()))
      .filter(tenant_filter(biz_proxy::Column::TenantId))
      .count(&state.db_admin).await.db_err()?;
    if owned != unique.len() as u64 { return Err(qadmin_core::i18n::biz("NOT_FOUND", None)); }

    biz_proxy_group_rel::Entity::delete_many()
      .filter(tenant_filter(biz_proxy_group_rel::Column::TenantId))
      .filter(biz_proxy_group_rel::Column::ProxyId.is_in(ids.clone()))
      .exec(&state.db_admin)
      .await
      .db_err()?;

    biz_proxy::Entity::delete_many()
      .filter(tenant_filter(biz_proxy::Column::TenantId))
      .filter(biz_proxy::Column::Id.is_in(ids))
      .exec(&state.db_admin)
      .await
      .db_err()?;

    Ok(())
  }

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
        let client = reqwest::Client::builder()
          .proxy(reqwest::Proxy::all(&url).unwrap_or_else(|_| reqwest::Proxy::http(&url).unwrap()))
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

  // ========== 分组管理 ==========

  pub async fn find_all_groups(state: &AppState) -> AppResult<Vec<biz_proxy_group::Model>> {
    biz_proxy_group::Entity::find()
      .filter(tenant_filter(biz_proxy_group::Column::TenantId))
      .order_by_asc(biz_proxy_group::Column::Sort)
      .order_by_asc(biz_proxy_group::Column::Id)
      .all(&state.db_admin)
      .await
      .db_err()
  }

  pub async fn find_group_by_id(state: &AppState, id: i32) -> AppResult<biz_proxy_group::Model> {
    biz_proxy_group::Entity::find_by_id(id)
      .filter(tenant_filter(biz_proxy_group::Column::TenantId))
      .one(&state.db_admin).await.db_err()?
      .ok_or_else(|| qadmin_core::i18n::biz("NOT_FOUND", None))
  }

  pub async fn create_group(
    state: &AppState,
    body: CreateProxyGroupBody,
    create_by: &str,
  ) -> AppResult<biz_proxy_group::Model> {
    validate_transport_profile(state, body.transport_config.as_ref().and_then(Option::as_ref)).await?;
    let now = time_utils::now_utc();
    let model = biz_proxy_group::ActiveModel {
      tenant_id: Set(tenant_context::tenant_for_insert()),
      name: Set(body.name),
      description: Set(body.description),
      status: Set(body.status.unwrap_or(1)),
      sort: Set(body.sort.unwrap_or(0)),
      transport_config: Set(sanitize_transport_config(body.transport_config.flatten())),
      create_by: Set(Some(create_by.to_string())),
      update_by: Set(Some(create_by.to_string())),
      create_time: Set(now),
      update_time: Set(now),
      ..Default::default()
    };
    let result = biz_proxy_group::Entity::insert(model)
      .exec(&state.db_admin)
      .await
      .db_err()?;

    Self::find_group_by_id(state, result.last_insert_id).await
  }

  pub async fn update_group(
    state: &AppState,
    id: i32,
    body: UpdateProxyGroupBody,
    update_by: &str,
  ) -> AppResult<()> {
    let group = Self::find_group_by_id(state, id).await?;
    validate_transport_profile(state, body.transport_config.as_ref().and_then(Option::as_ref)).await?;

    let now = time_utils::now_utc();
    let mut active: biz_proxy_group::ActiveModel = group.into();
    if let Some(name) = body.name {
      active.name = Set(name);
    }
    if let Some(desc) = body.description {
      active.description = Set(Some(desc));
    }
    if let Some(status) = body.status {
      active.status = Set(status);
    }
    if let Some(sort) = body.sort {
      active.sort = Set(sort);
    }
    if let Some(transport_config) = body.transport_config {
      active.transport_config = Set(sanitize_transport_config(transport_config));
    }
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);

    active.update(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn delete_group(state: &AppState, id: i32) -> AppResult<()> {
    Self::find_group_by_id(state, id).await?;
    // 级联删除关联关系
    biz_proxy_group_rel::Entity::delete_many()
      .filter(tenant_filter(biz_proxy_group_rel::Column::TenantId))
      .filter(biz_proxy_group_rel::Column::GroupId.eq(id))
      .exec(&state.db_admin)
      .await
      .db_err()?;

    biz_proxy_group::Entity::delete_many()
      .filter(biz_proxy_group::Column::Id.eq(id))
      .filter(tenant_filter(biz_proxy_group::Column::TenantId))
      .exec(&state.db_admin)
      .await
      .db_err()?;

    Ok(())
  }

  pub async fn get_proxy_group_ids(state: &AppState, proxy_id: i32) -> AppResult<Vec<i32>> {
    Self::find_by_id(state, proxy_id).await?;
    let rels = biz_proxy_group_rel::Entity::find()
      .filter(tenant_filter(biz_proxy_group_rel::Column::TenantId))
      .filter(biz_proxy_group_rel::Column::ProxyId.eq(proxy_id))
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok(rels.into_iter().map(|r| r.group_id).collect())
  }

  pub async fn get_proxies_group_ids(
    state: &AppState,
    proxy_ids: Vec<i32>,
  ) -> AppResult<HashMap<i32, Vec<i32>>> {
    if proxy_ids.is_empty() {
      return Ok(HashMap::new());
    }

    let rels = biz_proxy_group_rel::Entity::find()
      .filter(tenant_filter(biz_proxy_group_rel::Column::TenantId))
      .filter(biz_proxy_group_rel::Column::ProxyId.is_in(proxy_ids))
      .all(&state.db_admin)
      .await
      .db_err()?;

    let mut map: HashMap<i32, Vec<i32>> = HashMap::new();
    for rel in rels {
      map.entry(rel.proxy_id).or_default().push(rel.group_id);
    }
    Ok(map)
  }

  pub async fn set_proxy_groups(
    state: &AppState,
    proxy_id: i32,
    group_ids: Vec<i32>,
  ) -> AppResult<()> {
    Self::find_by_id(state, proxy_id).await?;
    let unique_ids: Vec<i32> = {
      let mut seen = std::collections::HashSet::new();
      group_ids
        .into_iter()
        .filter(|id| seen.insert(*id))
        .collect()
    };
    if !unique_ids.is_empty() {
      let owned = biz_proxy_group::Entity::find()
        .filter(biz_proxy_group::Column::Id.is_in(unique_ids.clone()))
        .filter(tenant_filter(biz_proxy_group::Column::TenantId))
        .count(&state.db_admin).await.db_err()?;
      if owned != unique_ids.len() as u64 { return Err(qadmin_core::i18n::biz("NOT_FOUND", None)); }
    }
    biz_proxy_group_rel::Entity::delete_many()
      .filter(tenant_filter(biz_proxy_group_rel::Column::TenantId))
      .filter(biz_proxy_group_rel::Column::ProxyId.eq(proxy_id))
      .exec(&state.db_admin).await.db_err()?;

    let now = time_utils::now_utc();
    for group_id in unique_ids {
      let rel = biz_proxy_group_rel::ActiveModel {
        tenant_id: Set(tenant_context::tenant_for_insert()),
        proxy_id: Set(proxy_id),
        group_id: Set(group_id),
        create_time: Set(now),
        update_time: Set(now),
          ..Default::default()
      };
      biz_proxy_group_rel::Entity::insert(rel)
        .exec(&state.db_admin)
        .await
        .db_err()?;
    }

    Ok(())
  }
}

// ========== 辅助函数 ==========

// 到期回退参数写入 ActiveModel（[人工决策-2026-06-14] 对齐 NestJS normalizeExpiryParams）
// 外层 None=字段缺省(保持 NotSet)，内层 None=显式 null(清除可空列)
// expires_at 为业务时区时间字符串，转 UTC 存储（对齐 NestJS parseBizTime（业务时区字符串→UTC））
fn apply_expiry_params(
  model: &mut biz_proxy::ActiveModel,
  expires_at: Option<Option<String>>,
  fallback_mode: Option<String>,
  backup_proxy_id: Option<Option<i32>>,
  expiry_warn_days: Option<i32>,
) {
  if let Some(expires_at) = expires_at {
    let dt = expires_at.as_deref().and_then(time_utils::parse_biz_time);
    model.expires_at = Set(dt);
  }
  if let Some(fallback_mode) = fallback_mode {
    model.fallback_mode = Set(fallback_mode);
  }
  if let Some(backup_proxy_id) = backup_proxy_id {
    model.backup_proxy_id = Set(backup_proxy_id);
  }
  if let Some(expiry_warn_days) = expiry_warn_days {
    model.expiry_warn_days = Set(expiry_warn_days);
  }
}

// 脱敏代理 URL（去除凭据）
fn mask_proxy_url(url: &str) -> String {
  // 匹配 protocol://user:pass@host:port 格式，替换为 protocol://***:***@host:port
  if let Some(at_pos) = url.find('@') {
    if let Some(scheme_end) = url.find("://") {
      let prefix = &url[..scheme_end + 3];
      let suffix = &url[at_pos..];
      return format!("{prefix}***:***{suffix}");
    }
  }
  url.to_string()
}

fn sanitize_transport_config(config: Option<serde_json::Value>) -> Option<serde_json::Value> {
  match config {
    Some(serde_json::Value::Object(map)) => {
      let cleaned = map
        .into_iter()
        .filter(|(_, value)| !value.is_null())
        .collect::<serde_json::Map<String, serde_json::Value>>();
      if cleaned.is_empty() { None } else { Some(serde_json::Value::Object(cleaned)) }
    }
    _ => None,
  }
}

// 简单校验代理 URL 格式：protocol://[user:pass@]host:port
// [人工决策-2026-06-14] 对齐 NestJS proxy_pool_utils ALLOWED_PROTOCOLS（复核 [人工决策-2026-06-08 03:13:58]）：
//   移除 socks4（Go 不支持 socks4 dial，跨端共享 DB 不再接受），接受 socks5/socks5h/socks5+tls
//   注：socks5→socks5h 归一化与 socks5+tls 自定义 TLS-over-SOCKS 拨号在 dial 侧（mod_relay），此处仅校验白名单
fn is_valid_proxy_url(url: &str) -> bool {
  let lower = url.to_lowercase();
  let has_scheme = lower.starts_with("http://")
    || lower.starts_with("https://")
    || lower.starts_with("socks5://")
    || lower.starts_with("socks5h://")
    || lower.starts_with("socks5+tls://");
  if !has_scheme {
    return false;
  }

  // 去掉 scheme，检查 host:port
  let rest = if let Some(idx) = url.find("://") {
    &url[idx + 3..]
  } else {
    return false;
  };
  // 跳过 user:pass@ 部分
  let host_part = if let Some(at_pos) = rest.find('@') {
    &rest[at_pos + 1..]
  } else {
    rest
  };
  // 必须包含端口（最后一个 : 后面是数字）
  if let Some(colon_pos) = host_part.rfind(':') {
    let port_str = &host_part[colon_pos + 1..];
    // 去掉可能的路径
    let port_str = port_str.split('/').next().unwrap_or("");
    port_str.parse::<u16>().is_ok()
  } else {
    false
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
