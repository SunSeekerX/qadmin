// 代理池 Redis 共享层
// 对标 NestJS: proxy_pool.service.ts 中的 Redis 同步部分
// 负责：配置同步、pub/sub 广播、运行态 5s flush、版本漂移自愈
// 分布式 half-open probe、健康检查、多 shard 聚合恢复

use std::collections::HashMap;
use std::sync::Arc;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::LazyLock;

use fred::prelude::*;
use qadmin_core::error::AppError;
use sea_orm::*;
use sea_orm::prelude::Expr;
use tokio::sync::{Mutex, OnceCell, RwLock};
use tracing::{error, info, warn};

use crate::entities::{biz_proxy, biz_proxy_config, biz_proxy_context_stats, biz_proxy_group, biz_proxy_group_rel, biz_tls_fingerprint_profile};
use crate::proxy_dto::HealthHistoryEntry;
use crate::proxy_pool_core::{CircuitState, ExpiredProxyFallback, ProxyGroupConfig, ProxyMysqlDelta, ProxyPoolRuntime, ProxyRequestLogEntry, ProxyRuntimeState, ProxyStaticConfig, ProxySwitchLogEntry, aggregate_shard_stats, classify_proxy_error_from_status, compute_dynamic_weight, now_ms};
use crate::proxy_service::ProxyService;
use crate::redis_keys;

// ClickHouse 请求日志 ring 上限（对标 NestJS REQUEST_LOG_RING_LIMIT）
const REQUEST_LOG_RING_LIMIT: usize = 50_000;
// ClickHouse 切换日志 buffer 上限（对标 NestJS SWITCH_LOG_BUFFER_LIMIT）
const SWITCH_LOG_BUFFER_LIMIT: usize = 5_000;

// 当前进程 shard 标识: "{hostname}_rust_{pid}"
pub static SHARD_ID: LazyLock<String> = LazyLock::new(|| {
  format!("{}_rust_{}", qadmin_core::worker::worker_hostname(), std::process::id())
});

const HEALTH_CHECK_CONFIG_KEY: &str = "health_check";

// 代理池共享状态（跨请求共享）
pub struct ProxyPoolState {
  pub runtime: RwLock<ProxyPoolRuntime>,
  pub local_version: AtomicU64,
  pub redis: fred::clients::Pool,
  pub db: DatabaseConnection,
  // 统计日志缓冲区（本实例内存，10s flush ClickHouse；日志允许丢失）
  request_log_buffer: Mutex<Vec<ProxyRequestLogEntry>>,
  switch_log_buffer: Mutex<Vec<ProxySwitchLogEntry>>,
  // biz_proxy 主表累计增量（本实例内存，60s 回写）
  mysql_delta: Mutex<HashMap<i32, ProxyMysqlDelta>>,
  // ClickHouse 客户端（从环境变量懒加载；无 CLICKHOUSE_URL 则为 None，跳过 CH flush）
  ch_client: OnceCell<Option<clickhouse::Client>>,
}

impl ProxyPoolState {
  pub fn new(redis: fred::clients::Pool, db: DatabaseConnection) -> Self {
    Self {
      runtime: RwLock::new(ProxyPoolRuntime::new()),
      local_version: AtomicU64::new(0),
      redis,
      db,
      request_log_buffer: Mutex::new(Vec::new()),
      switch_log_buffer: Mutex::new(Vec::new()),
      mysql_delta: Mutex::new(HashMap::new()),
      ch_client: OnceCell::new(),
    }
  }

  // 懒加载 ClickHouse 客户端：从环境变量构造（与 core/config.rs 读取的变量一致）
  // 无 CLICKHOUSE_URL 时返回 None，CH flush 静默跳过（对齐 NestJS CH 可选）
  async fn clickhouse(&self) -> Option<&clickhouse::Client> {
    self.ch_client.get_or_init(|| async {
      let url = std::env::var("CLICKHOUSE_URL").ok()?;
      let user = std::env::var("CLICKHOUSE_USER").unwrap_or_else(|_| "default".to_string());
      let password = std::env::var("CLICKHOUSE_PASSWORD").unwrap_or_default();
      let database = std::env::var("CLICKHOUSE_DATABASE").unwrap_or_else(|_| "qadmin".to_string());
      Some(clickhouse::Client::default()
        .with_url(url)
        .with_user(user)
        .with_password(password)
        .with_database(database))
    }).await.as_ref()
  }

  // ========== 初始化 ==========

  // 从 MySQL 加载静态配置到内存
  pub async fn load_from_database(&self) -> Result<(), String> {
    let proxies = biz_proxy::Entity::find()
      .all(&self.db)
      .await
      .map_err(|e| format!("加载代理失败: {e}"))?;

    let groups = biz_proxy_group::Entity::find()
      .all(&self.db)
      .await
      .map_err(|e| format!("加载分组失败: {e}"))?;

    let rels = biz_proxy_group_rel::Entity::find()
      .all(&self.db)
      .await
      .map_err(|e| format!("加载关联失败: {e}"))?;

    let mut runtime = self.runtime.write().await;
    runtime.clear_configs();
    runtime.group_proxy_ids.clear();

    // 填充分组元数据
    for group in &groups {
      runtime.insert_group_config(group.id, ProxyGroupConfig {
        id: group.id,
        tenant_id: group.tenant_id,
        name: group.name.clone(),
        description: group.description.clone().unwrap_or_default(),
        status: group.status,
        sort: group.sort,
      });
    }

    // 构建 proxyId -> groupIds 映射
    let mut proxy_group_map: HashMap<i32, Vec<i32>> = HashMap::new();
    for rel in &rels {
      proxy_group_map.entry(rel.proxy_id).or_default().push(rel.group_id);
      runtime.group_proxy_ids.entry(rel.group_id).or_default().push(rel.proxy_id);
    }

    // 去重 group_proxy_ids
    for ids in runtime.group_proxy_ids.values_mut() {
      ids.sort();
      ids.dedup();
    }

    for proxy in &proxies {
      runtime.insert_proxy_config(proxy.id, ProxyStaticConfig {
        id: proxy.id,
        tenant_id: proxy.tenant_id,
        name: proxy.name.clone(),
        url: proxy.url.clone(),
        status: proxy.status,
        is_healthy: proxy.is_healthy == 1,
        base_weight: proxy.base_weight,
        tier: proxy.tier,
        group_ids: proxy_group_map.get(&proxy.id).cloned().unwrap_or_default(),
        soft_concurrency_limit: proxy.soft_concurrency_limit,
        hard_concurrency_limit: proxy.hard_concurrency_limit,
        // [人工决策-2026-06-14] 到期回退列映射到内存配置，供 get_expired_proxies/count_expiring_soon 读取
        expires_at_ms: proxy.expires_at.map(datetime_to_epoch_ms),
        fallback_mode: proxy.fallback_mode.clone(),
        backup_proxy_id: proxy.backup_proxy_id,
        expiry_warn_days: proxy.expiry_warn_days,
      });
    }

    info!("代理池加载完成: {} 个代理, {} 个分组", proxies.len(), groups.len());
    Ok(())
  }

  // 从 Redis 重建内存 L1（收到 Pub/Sub 配置变更后调用，禁止盲刷 MySQL）
  // 对齐 NestJS proxy_pool.service.ts:403-441 reloadFromRedis：
  // 读 seed_configs_to_redis 写入的 configs/groups hash + group members set，重建 proxy_configs/group_configs/group_proxy_ids
  pub async fn reload_from_redis(&self) -> Result<(), String> {
    let configs_raw: HashMap<String, String> = self.redis.hgetall(redis_keys::configs()).await.map_err(|e| format!("读取 Redis configs 失败: {e}"))?;
    let groups_raw: HashMap<String, String> = self.redis.hgetall(redis_keys::groups()).await.map_err(|e| format!("读取 Redis groups 失败: {e}"))?;

    let mut runtime = self.runtime.write().await;
    runtime.clear_configs();
    runtime.group_proxy_ids.clear();

    // 解析 configs hash（JSON 结构同 proxy_config_json，camelCase）→ ProxyStaticConfig
    for (id_str, json) in &configs_raw {
      let value: serde_json::Value = match serde_json::from_str(json) { Ok(v) => v, Err(e) => { error!("解析代理配置失败 id={id_str}: {e}"); continue; } };
      let id: i32 = match id_str.parse() { Ok(id) => id, Err(_) => continue };
      runtime.insert_proxy_config(id, ProxyStaticConfig {
        id,
        tenant_id: value["tenantId"].as_i64().unwrap_or(0) as i32,
        name: value["name"].as_str().unwrap_or_default().to_string(),
        url: value["url"].as_str().unwrap_or_default().to_string(),
        status: value["status"].as_i64().unwrap_or(0) as i8,
        is_healthy: value["isHealthy"].as_bool().unwrap_or(false),
        base_weight: value["baseWeight"].as_i64().unwrap_or(0) as i32,
        tier: value["tier"].as_i64().unwrap_or(0) as i8,
        group_ids: value["groupIds"].as_array().map(|a| a.iter().filter_map(|v| v.as_i64().map(|n| n as i32)).collect()).unwrap_or_default(),
        soft_concurrency_limit: value["softConcurrencyLimit"].as_i64().unwrap_or(0) as i32,
        hard_concurrency_limit: value["hardConcurrencyLimit"].as_i64().unwrap_or(0) as i32,
        expires_at_ms: value["expiresAtMs"].as_u64(),
        fallback_mode: value["fallbackMode"].as_str().unwrap_or_default().to_string(),
        backup_proxy_id: value["backupProxyId"].as_i64().map(|n| n as i32),
        expiry_warn_days: value["expiryWarnDays"].as_i64().unwrap_or(0) as i32,
      });
    }

    // 解析 groups hash（ProxyGroupConfig 带 rename_all=camelCase，transportConfig 等多余字段被忽略）
    for (id_str, json) in &groups_raw {
      match serde_json::from_str::<ProxyGroupConfig>(json) {
        Ok(group) => { runtime.insert_group_config(group.id, group); }
        Err(e) => error!("解析分组配置失败 id={id_str}: {e}"),
      }
    }

    // 重建 group_proxy_ids：逐分组读 group members set（对齐 NestJS smembers groupMembers）
    let group_ids: Vec<i32> = runtime.group_configs.keys().copied().collect();
    drop(runtime);
    let mut group_proxy_ids: HashMap<i32, Vec<i32>> = HashMap::new();
    for group_id in group_ids {
      let members: Vec<String> = self.redis.smembers(redis_keys::group_members(group_id)).await.map_err(|e| format!("读取 group members 失败 group={group_id}: {e}"))?;
      let mut ids: Vec<i32> = members.iter().filter_map(|m| m.parse().ok()).collect();
      ids.sort();
      ids.dedup();
      if !ids.is_empty() { group_proxy_ids.insert(group_id, ids); }
    }
    let mut runtime = self.runtime.write().await;
    runtime.group_proxy_ids = group_proxy_ids;

    info!("代理池从 Redis 重建完成: {} 个代理, {} 个分组", runtime.proxy_configs.len(), runtime.group_configs.len());
    Ok(())
  }

  // 确保 Redis 有配置（启动时为空则 seed-if-absent，已有则只读版本号）
  // [人工决策-2026-06-13] 对齐 NestJS ensureRedisState：启动不清场，seed-if-absent + 抢锁，不 DEL 共享 key（原 [人工决策-2026-06-04]）
  pub async fn ensure_redis_state(&self) -> Result<(), String> {
    let exists: bool = self.redis.exists(redis_keys::configs()).await.unwrap_or(false);
    if exists {
      let ver: u64 = self.redis.get(redis_keys::route_version()).await.unwrap_or(0);
      self.local_version.store(ver, Ordering::Relaxed);
      info!("Redis 配置已存在 (version={ver})");
      return Ok(());
    }

    // Redis 为空：抢 seed 锁，只允许一个后端从 MySQL 种子（双重检查避免锁内 race）
    info!("Redis 配置为空，尝试获取 seed 锁从 MySQL 种子...");
    let token = self.try_acquire_sync_lock(redis_keys::seed_lock()).await;
    match token {
      Some(token) => {
        let result = if self.redis.exists(redis_keys::configs()).await.unwrap_or(false) {
          let ver: u64 = self.redis.get(redis_keys::route_version()).await.unwrap_or(0);
          self.local_version.store(ver, Ordering::Relaxed);
          Ok(())
        } else {
          self.seed_configs_to_redis().await
        };
        self.release_sync_lock(redis_keys::seed_lock(), &token).await;
        result
      }
      // 未抢到锁：其他后端正在种子，等待后读版本号（对齐 NestJS lock-miss 兜底）
      None => {
        tokio::time::sleep(std::time::Duration::from_millis(2000)).await;
        let ver: u64 = self.redis.get(redis_keys::route_version()).await.unwrap_or(0);
        self.local_version.store(ver, Ordering::Relaxed);
        info!("未获取到 seed 锁，等待后读取 version={ver}");
        Ok(())
      }
    }
  }

  // seed-if-absent：用 HSETNX/SADD/SETNX 逐条种子，不 DEL 共享 key（启动时绝不抹掉运行中 peer 的状态）
  // 对齐 NestJS seedConfigsToRedis
  async fn seed_configs_to_redis(&self) -> Result<(), String> {
    let proxies = biz_proxy::Entity::find().all(&self.db).await.map_err(|e| format!("加载代理失败: {e}"))?;
    let groups = biz_proxy_group::Entity::find().all(&self.db).await.map_err(|e| format!("加载分组失败: {e}"))?;
    let rels = biz_proxy_group_rel::Entity::find().all(&self.db).await.map_err(|e| format!("加载关联失败: {e}"))?;

    let mut proxy_group_map: HashMap<i32, Vec<i32>> = HashMap::new();
    for rel in &rels {
      proxy_group_map.entry(rel.proxy_id).or_default().push(rel.group_id);
    }

    // HSETNX configs：已存在的 field 跳过，不覆盖
    for proxy in &proxies {
      let json = serde_json::to_string(&proxy_config_json(proxy, proxy_group_map.get(&proxy.id).cloned().unwrap_or_default())).unwrap_or_default();
      let _: Result<bool, _> = self.redis.hsetnx(redis_keys::configs(), proxy.id.to_string().as_str(), json.as_str()).await;
    }
    // HSETNX groups
    for group in &groups {
      let json = serde_json::to_string(&group_config_json(group)).unwrap_or_default();
      let _: Result<bool, _> = self.redis.hsetnx(redis_keys::groups(), group.id.to_string().as_str(), json.as_str()).await;
    }
    // SADD group members（SADD 本身幂等，不 DEL 现有成员）
    let group_proxy_ids = build_group_proxy_ids(&rels);
    for (group_id, proxy_ids) in &group_proxy_ids {
      let key = redis_keys::group_members(*group_id);
      for pid in proxy_ids {
        let _: Result<(), _> = self.redis.sadd(&key, pid.to_string().as_str()).await;
      }
    }

    // SETNX version=1：已有则保留 peer 的版本号
    let _: Result<bool, _> = self.redis.set(
      redis_keys::route_version(),
      "1",
      None,
      Some(SetOptions::NX),
      false,
    ).await;
    let ver: u64 = self.redis.get(redis_keys::route_version()).await.unwrap_or(0);
    self.local_version.store(ver, Ordering::Relaxed);

    info!("代理池配置已 seed 到 Redis (version={ver})");
    Ok(())
  }

  // 增量 reconcile 同步配置到 Redis（运行时变更用，不 DEL 共享 hash key，防止抹掉其他后端数据）
  // 分布式锁 qadmin:lock:proxy:reconcile 三端共享，防止多后端同时全量 reconcile 互相覆盖
  // [人工决策-2026-06-13] 对齐 NestJS syncConfigsToRedis：抢锁 + 增量 reconcile + CAS INCR（原 [人工决策-2026-06-04]）
  pub async fn sync_configs_to_redis(&self) -> Result<(), String> {
    let token = self.try_acquire_sync_lock(redis_keys::reconcile_lock()).await;
    let Some(token) = token else {
      warn!("sync_configs_to_redis 未获取到锁，本次同步跳过（其他后端正在 reconcile）");
      return Ok(());
    };
    let result = self.sync_configs_to_redis_inner().await;
    self.release_sync_lock(redis_keys::reconcile_lock(), &token).await;
    result
  }

  async fn sync_configs_to_redis_inner(&self) -> Result<(), String> {
    // ========== 快照读阶段（读失败则中止，不做半成品同步） ==========
    let pre_version: u64 = self.redis.get(redis_keys::route_version()).await.unwrap_or(0);
    let existing_config_ids: Vec<String> = self.redis.hkeys(redis_keys::configs()).await.map_err(|e| format!("读取 Redis 配置快照失败: {e}"))?;
    let existing_group_ids: Vec<String> = self.redis.hkeys(redis_keys::groups()).await.map_err(|e| format!("读取 Redis 分组快照失败: {e}"))?;

    // 构建本地期望状态
    let proxies = biz_proxy::Entity::find().all(&self.db).await.map_err(|e| format!("加载代理失败: {e}"))?;
    let groups = biz_proxy_group::Entity::find().all(&self.db).await.map_err(|e| format!("加载分组失败: {e}"))?;
    let rels = biz_proxy_group_rel::Entity::find().all(&self.db).await.map_err(|e| format!("加载关联失败: {e}"))?;
    let mut proxy_group_map: HashMap<i32, Vec<i32>> = HashMap::new();
    for rel in &rels {
      proxy_group_map.entry(rel.proxy_id).or_default().push(rel.group_id);
    }

    let mut config_writes: HashMap<String, String> = HashMap::new();
    let mut local_config_ids: std::collections::HashSet<String> = std::collections::HashSet::new();
    for proxy in &proxies {
      let id_str = proxy.id.to_string();
      local_config_ids.insert(id_str.clone());
      config_writes.insert(id_str, serde_json::to_string(&proxy_config_json(proxy, proxy_group_map.get(&proxy.id).cloned().unwrap_or_default())).unwrap_or_default());
    }
    let mut group_writes: HashMap<String, String> = HashMap::new();
    let mut local_group_ids: std::collections::HashSet<String> = std::collections::HashSet::new();
    for group in &groups {
      let id_str = group.id.to_string();
      local_group_ids.insert(id_str.clone());
      group_writes.insert(id_str, serde_json::to_string(&group_config_json(group)).unwrap_or_default());
    }
    let group_proxy_ids = build_group_proxy_ids(&rels);

    // 扫描 Redis 存活的 groupMembers key，标记 MySQL 不存在的孤儿 key
    let orphan_member_keys = self.scan_orphan_member_keys(&local_group_ids).await.map_err(|e| format!("SCAN group members 快照失败: {e}"))?;

    // 读每个分组现有成员，算出 toAdd/toRem 差量（读失败中止整次同步）
    struct MemberDiff { key: String, to_add: Vec<String>, to_rem: Vec<String> }
    let mut member_diffs: Vec<MemberDiff> = Vec::new();
    for (group_id, proxy_ids) in &group_proxy_ids {
      let key = redis_keys::group_members(*group_id);
      let existing: Vec<String> = self.redis.smembers(&key).await.map_err(|e| format!("读取 group members 快照失败: {e}"))?;
      let desired: std::collections::HashSet<String> = proxy_ids.iter().map(|p| p.to_string()).collect();
      let to_rem: Vec<String> = existing.into_iter().filter(|m| !desired.contains(m)).collect();
      let to_add: Vec<String> = proxy_ids.iter().map(|p| p.to_string()).collect();
      if !to_add.is_empty() || !to_rem.is_empty() {
        member_diffs.push(MemberDiff { key, to_add, to_rem });
      }
    }

    // ========== 写入前版本校验：快照读期间若版本已变，放弃本次同步 ==========
    let mid_version: u64 = self.redis.get(redis_keys::route_version()).await.unwrap_or(0);
    if mid_version != pre_version {
      warn!("reconcile 快照读完后版本已变化 pre={pre_version} mid={mid_version}，放弃本次同步");
      return Ok(());
    }

    // ========== 原子写入阶段（pipeline 一次性提交，不 DEL 共享 hash） ==========
    let pipe = self.redis.next().pipeline();
    for (id, json) in &config_writes {
      let _: Result<(), _> = pipe.hset(redis_keys::configs(), (id.as_str(), json.as_str())).await;
    }
    for id in &existing_config_ids {
      if !local_config_ids.contains(id) {
        let _: Result<(), _> = pipe.hdel(redis_keys::configs(), id.as_str()).await;
      }
    }
    for (id, json) in &group_writes {
      let _: Result<(), _> = pipe.hset(redis_keys::groups(), (id.as_str(), json.as_str())).await;
    }
    for id in &existing_group_ids {
      if !local_group_ids.contains(id) {
        let _: Result<(), _> = pipe.hdel(redis_keys::groups(), id.as_str()).await;
      }
    }
    for key in &orphan_member_keys {
      let _: Result<(), _> = pipe.del(key.as_str()).await;
    }
    for diff in &member_diffs {
      if !diff.to_rem.is_empty() {
        let _: Result<(), _> = pipe.srem(diff.key.as_str(), diff.to_rem.clone()).await;
      }
      if !diff.to_add.is_empty() {
        let _: Result<(), _> = pipe.sadd(diff.key.as_str(), diff.to_add.clone()).await;
      }
    }
    pipe.all::<()>().await.map_err(|e| format!("配置增量同步到 Redis 失败: {e}"))?;

    // CAS INCR：只在版本仍等于 mid_version 时 INCR（防止覆盖其他后端 pipeline 期间的 CRUD 写入）
    let cas: i64 = self.redis.eval(
      redis_keys::LUA_CAS_INCR_VERSION,
      &[redis_keys::route_version()],
      &[mid_version.to_string()],
    ).await.map_err(|e| format!("CAS INCR Lua 执行失败: {e}"))?;
    if cas == 0 {
      // CAS 失败：版本被并发 CRUD 改过，从 MySQL 完整重建修复（对齐 NestJS/Go CAS 修复路径）
      warn!("reconcile CAS 发现并发写入 (expected={mid_version})，从 MySQL 完整重建修复");
      return self.fix_reconcile_full_rebuild().await;
    }

    let ver: u64 = self.redis.get(redis_keys::route_version()).await.unwrap_or(0);
    self.local_version.store(ver, Ordering::Relaxed);
    info!("代理池配置已增量同步到 Redis (version={ver})");
    Ok(())
  }

  // CAS 修复路径：从 MySQL 完整重建 Redis（upsert + 删孤儿 + 再 CAS INCR；二次冲突则不更新版本，5s 版本漂移兜底）
  async fn fix_reconcile_full_rebuild(&self) -> Result<(), String> {
    // 重新从 DB 加载内存映射（内部已清空旧映射）
    self.load_from_database().await?;
    let proxies = biz_proxy::Entity::find().all(&self.db).await.map_err(|e| format!("加载代理失败: {e}"))?;
    let groups = biz_proxy_group::Entity::find().all(&self.db).await.map_err(|e| format!("加载分组失败: {e}"))?;
    let rels = biz_proxy_group_rel::Entity::find().all(&self.db).await.map_err(|e| format!("加载关联失败: {e}"))?;
    let mut proxy_group_map: HashMap<i32, Vec<i32>> = HashMap::new();
    for rel in &rels {
      proxy_group_map.entry(rel.proxy_id).or_default().push(rel.group_id);
    }
    let local_config_ids: std::collections::HashSet<String> = proxies.iter().map(|p| p.id.to_string()).collect();
    let local_group_ids: std::collections::HashSet<String> = groups.iter().map(|g| g.id.to_string()).collect();

    let fix_existing_configs: Vec<String> = self.redis.hkeys(redis_keys::configs()).await.map_err(|e| format!("CAS 修复读取 Redis configs 失败: {e}"))?;
    let fix_existing_groups: Vec<String> = self.redis.hkeys(redis_keys::groups()).await.map_err(|e| format!("CAS 修复读取 Redis groups 失败: {e}"))?;
    let orphan_member_keys = self.scan_orphan_member_keys(&local_group_ids).await.map_err(|e| format!("CAS 修复 SCAN group members 失败: {e}"))?;
    let group_proxy_ids = build_group_proxy_ids(&rels);

    // pipeline 前读 version，写完用 CAS 检测修复期间的并发写入
    let fix_pre_version: u64 = self.redis.get(redis_keys::route_version()).await.unwrap_or(0);

    let pipe = self.redis.next().pipeline();
    for proxy in &proxies {
      let json = serde_json::to_string(&proxy_config_json(proxy, proxy_group_map.get(&proxy.id).cloned().unwrap_or_default())).unwrap_or_default();
      let _: Result<(), _> = pipe.hset(redis_keys::configs(), (proxy.id.to_string().as_str(), json.as_str())).await;
    }
    for id in &fix_existing_configs {
      if !local_config_ids.contains(id) {
        let _: Result<(), _> = pipe.hdel(redis_keys::configs(), id.as_str()).await;
      }
    }
    for group in &groups {
      let json = serde_json::to_string(&group_config_json(group)).unwrap_or_default();
      let _: Result<(), _> = pipe.hset(redis_keys::groups(), (group.id.to_string().as_str(), json.as_str())).await;
    }
    for id in &fix_existing_groups {
      if !local_group_ids.contains(id) {
        let _: Result<(), _> = pipe.hdel(redis_keys::groups(), id.as_str()).await;
      }
    }
    // 修复路径对存活分组的成员 DEL 后重写（本地分组 key 全量重置；孤儿 key 单独 DEL）
    for (group_id, proxy_ids) in &group_proxy_ids {
      let key = redis_keys::group_members(*group_id);
      let _: Result<(), _> = pipe.del(key.as_str()).await;
      if !proxy_ids.is_empty() {
        let members: Vec<String> = proxy_ids.iter().map(|p| p.to_string()).collect();
        let _: Result<(), _> = pipe.sadd(key.as_str(), members).await;
      }
    }
    for key in &orphan_member_keys {
      let _: Result<(), _> = pipe.del(key.as_str()).await;
    }
    pipe.all::<()>().await.map_err(|e| format!("CAS 修复完整写入失败: {e}"))?;

    let fix_cas: i64 = self.redis.eval(
      redis_keys::LUA_CAS_INCR_VERSION,
      &[redis_keys::route_version()],
      &[fix_pre_version.to_string()],
    ).await.map_err(|e| format!("CAS 修复路径 Lua 执行失败: {e}"))?;
    if fix_cas == 0 {
      // 二次并发冲突：不更新 local_version，5s 版本漂移检测兜底重新同步
      warn!("reconcile CAS 修复路径再次并发冲突，不更新 local_version（version drift 5s 兜底）");
      return Ok(());
    }

    // 修复后重建本实例路由表 + 广播已生效的新版本（version drift 让其他端感知）
    {
      let mut runtime = self.runtime.write().await;
      runtime.rebuild_all_route_tables();
    }
    self.local_version.store(fix_pre_version + 1, Ordering::Relaxed);
    self.publish_config_changed().await;
    info!("reconcile CAS 修复完成，已从 MySQL 完整重建 Redis (version={})", fix_pre_version + 1);
    Ok(())
  }

  // 扫描 Redis 中存活的 groupMembers key，返回 MySQL 不存在分组的孤儿 key
  async fn scan_orphan_member_keys(&self, local_group_ids: &std::collections::HashSet<String>) -> Result<Vec<String>, fred::error::Error> {
    let prefix = redis_keys::GROUP_MEMBERS_PREFIX;
    let scan_pattern = redis_keys::group_members_scan_pattern();
    let mut orphans: Vec<String> = Vec::new();
    let mut cursor = "0".to_string();
    loop {
      let (next_cursor, keys): (String, Vec<String>) = self.redis.scan_page(cursor.as_str(), scan_pattern.as_str(), Some(100), None).await?;
      cursor = next_cursor;
      for key in &keys {
        let gid = &key[prefix.len()..];
        if !local_group_ids.contains(gid) { orphans.push(key.clone()); }
      }
      if cursor == "0" { break; }
    }
    Ok(orphans)
  }

  // ========== 同步分布式锁原语（SET PX NX + compare-and-del 释放，三端语义一致） ==========

  // 抢同步锁：SET EX NX，拿不到返回 None
  async fn try_acquire_sync_lock(&self, lock_key: &str) -> Option<String> {
    let token = format!("{}:{}", *SHARD_ID, now_ms());
    let ok: bool = self.redis.set(
      lock_key,
      token.as_str(),
      Some(Expiration::EX(redis_keys::TTL_SYNC_LOCK)),
      Some(SetOptions::NX),
      false,
    ).await.unwrap_or(false);
    if ok { Some(token) } else { None }
  }

  // 释放同步锁：compare-and-del（只有持有者能释放）
  async fn release_sync_lock(&self, lock_key: &str, token: &str) {
    let _: Result<i64, _> = self.redis.eval(
      redis_keys::LUA_RELEASE_LOCK,
      &[lock_key],
      &[token],
    ).await;
  }

  // 单个代理 config 写入 Redis（健康变化时用，避免全量覆写）
  // 对齐 NestJS: redis.hset(ProxyPoolKeys.configs, String(proxyId), JSON.stringify(config))
  async fn sync_single_proxy_config(&self, proxy_id: i32) {
    let proxy = match biz_proxy::Entity::find_by_id(proxy_id).one(&self.db).await {
      Ok(Some(proxy)) => proxy,
      _ => return,
    };
    let group_ids = biz_proxy_group_rel::Entity::find()
      .filter(biz_proxy_group_rel::Column::ProxyId.eq(proxy_id))
      .all(&self.db)
      .await
      .unwrap_or_default()
      .into_iter()
      .map(|rel| rel.group_id)
      .collect::<Vec<_>>();
    let json = serde_json::to_string(&proxy_config_json(&proxy, group_ids)).unwrap_or_default();
    let _: Result<(), _> = self.redis.hset(redis_keys::configs(), (proxy_id.to_string().as_str(), json.as_str())).await;
    // INCR 版本号（让其他实例感知变化）
    let ver: u64 = self.redis.incr(redis_keys::route_version()).await.unwrap_or(1);
    self.local_version.store(ver, Ordering::Relaxed);
  }

  // ========== Pub/Sub (Phase 4.1) ==========

  // 广播配置变更: 读取当前版本号 + PUBLISH（不再 INCR，版本由 sync_configs_to_redis 递增）
  pub async fn publish_config_changed(&self) {
    let ver = self.local_version.load(Ordering::Relaxed);
    let _: Result<i64, _> = self.redis.next().publish(redis_keys::config_changed_channel(), ver.to_string().as_str()).await;
  }

  // ========== 配置变更通知 (Phase 4.2) ==========

  // 管理后台 mutation 后调用：重载 -> 同步 Redis -> 重建路由 -> 广播
  pub async fn notify_config_changed(&self) {
    if let Err(e) = self.load_from_database().await { error!("重新加载配置失败: {e}"); return; }
    if let Err(e) = self.sync_configs_to_redis().await { error!("同步 Redis 失败: {e}"); return; }
    let mut runtime = self.runtime.write().await;
    runtime.rebuild_all_route_tables();
    drop(runtime);
    self.publish_config_changed().await;
  }

  // ========== 运行态 Redis 同步 (Phase 3.5 HSET + Phase 9 GC) ==========

  // 5s flush: 将内存运行态同步到 Redis
  pub async fn flush_stats_to_redis(&self) {
    let now = now_ms();
    let mut runtime = self.runtime.write().await;

    // GC: 120s 无活跃的 state 删除
    let gc_threshold = now.saturating_sub(120_000);
    let stale_keys: Vec<String> = runtime.proxy_states.iter()
      .filter(|(_, state)| state.last_active_ms > 0 && state.last_active_ms < gc_threshold)
      .map(|(key, _)| key.clone())
      .collect();
    for key in &stale_keys {
      runtime.remove_proxy_state(key);
    }

    let keys: Vec<String> = runtime.proxy_states.keys().cloned().collect();
    drop(runtime);
    for batch in keys.chunks(500) {
      let entries: Vec<_> = {
        let runtime = self.runtime.read().await;
        batch.iter().filter_map(|key| runtime.proxy_states.get(key))
          .map(|state| (state.proxy_id, redis_keys::stats(state.proxy_id, &state.context_key), state.serialize())).collect()
      };
      self.write_stats_batch(&entries, SHARD_ID.as_str()).await;
    }
  }

  async fn write_stats_batch(&self, entries: &[(i32, String, String)], shard: &str) {
    let ttl = redis_keys::TTL_STATS.to_string();
    for batch in entries.chunks(500) {
      let pipe = self.redis.next().pipeline();
      for (proxy_id, key, serialized) in batch {
        let index = redis_keys::stats_keys(*proxy_id);
        let queued: Result<(), _> = pipe.custom(fred::cmd!("EVAL", hash: fred::types::ClusterHash::Offset(2)),
          vec![redis_keys::LUA_WRITE_STATS, "2", key.as_str(), index.as_str(), shard, serialized.as_str(), ttl.as_str()]).await;
        if let Err(e) = queued { error!("排队写入代理统计失败 [proxy={proxy_id}]: {e}"); return; }
      }
      if let Err(e) = pipe.all::<Vec<i64>>().await { error!("写入代理统计及索引失败: {e}"); }
    }
  }

  // 5s Phase 2: SCAN 所有 shard 读回聚合（对齐 NestJS syncStatsToRedis Phase 2）
  pub async fn aggregate_remote_shards(&self) {
    let prefix = redis_keys::STATS_PREFIX;
    let now = now_ms();
    let active_threshold = now.saturating_sub(30_000); // 30s 内活跃

    // Phase 2a: 收集所有 stats key 的远程 shard 数据
    struct AggEntry {
      proxy_id: i32,
      context_key: String,
      active_states: Vec<ProxyRuntimeState>,
    }
    let mut entries: Vec<AggEntry> = Vec::new();

    let mut cursor = "0".to_string();
    loop {
      let (next_cursor, keys): (String, Vec<String>) = match self.redis.scan_page(cursor.as_str(), &format!("{prefix}*"), Some(100), None).await {
        Ok(r) => r,
        Err(_) => break,
      };
      cursor = next_cursor;

      for key in &keys {
        if key.ends_with(":probe") { continue; }
        let suffix = &key[prefix.len()..];
        let colon_idx = match suffix.find(':') { Some(i) => i, None => continue };
        let proxy_id: i32 = match suffix[..colon_idx].parse() { Ok(id) => id, Err(_) => continue };
        let context_key = suffix[colon_idx + 1..].to_string();

        let fields: HashMap<String, String> = match self.redis.hgetall(key).await {
          Ok(f) => f,
          Err(e) => {
            let err_str = format!("{e}");
            if err_str.contains("WRONGTYPE") {
              let _: Result<(), _> = self.redis.del(key).await;
            }
            continue;
          }
        };
        if fields.is_empty() { continue; }

        let mut active_states: Vec<ProxyRuntimeState> = Vec::new();
        let mut stale_shards: Vec<String> = Vec::new();
        for (shard_id, json_str) in &fields {
          match ProxyRuntimeState::deserialize(proxy_id, context_key.clone(), json_str) {
            Some(state) if state.last_active_ms >= active_threshold => {
              active_states.push(state);
            }
            _ => { stale_shards.push(shard_id.clone()); }
          }
        }

        // HDEL 过期 shard
        for shard in &stale_shards {
          let _: Result<(), _> = self.redis.hdel(key, shard.as_str()).await;
        }

        entries.push(AggEntry { proxy_id, context_key, active_states });
      }

      if cursor == "0" { break; }
    }

    // Phase 2b: 获取写锁，批量更新 proxy_states
    if entries.is_empty() { return; }

    let mut runtime = self.runtime.write().await;
    for entry in &mut entries {
      let state_key = format!("{}:{}", entry.proxy_id, entry.context_key);

      if entry.active_states.is_empty() {
        // 所有 shard 过期: 移除本地 state，重建路由
        if runtime.remove_proxy_state(&state_key).is_some() {
          let group_ids: Vec<i32> = runtime.proxy_configs.get(&entry.proxy_id)
            .map(|c| c.group_ids.clone()).unwrap_or_default();
          for group_id in &group_ids {
            runtime.rebuild_context_route_entry(*group_id, &entry.context_key);
          }
        }
        continue;
      }

      let config = match runtime.proxy_configs.get(&entry.proxy_id) {
        Some(c) => c.clone(),
        None => continue,
      };

      // 聚合: 熔断取最严格, 慢启动取最早, lastActive 取最大
      let worst_circuit = entry.active_states.iter()
        .map(|s| match s.circuit_breaker.state {
          CircuitState::Open => 2u8,
          CircuitState::HalfOpen => 1,
          CircuitState::Closed => 0,
        })
        .max()
        .unwrap_or(0);
      let worst_state = match worst_circuit {
        2 => CircuitState::Open,
        1 => CircuitState::HalfOpen,
        _ => CircuitState::Closed,
      };

      let earliest_slow_start = entry.active_states.iter()
        .filter_map(|s| s.slow_start.start_time_ms())
        .min();

      let newest_active = entry.active_states.iter().map(|s| s.last_active_ms).max().unwrap_or(0);

      // 聚合统计用于权重计算
      let aggregated = aggregate_shard_stats(&mut entry.active_states);

      let has_local = runtime.proxy_states.contains_key(&state_key);
      if !has_local {
        // 本地不存在: 取最活跃 shard 的完整数据作为基础（对齐 NestJS: 取 newest shard 再聚合）
        let newest_idx = entry.active_states.iter()
          .enumerate()
          .max_by_key(|(_, s)| s.last_active_ms)
          .map(|(i, _)| i)
          .unwrap_or(0);
        let base = entry.active_states.swap_remove(newest_idx);
        runtime.insert_proxy_state(state_key.clone(), base);
      }
      let target = runtime.proxy_states.get_mut(&state_key).unwrap();

      // 合并熔断状态
      let local_severity = match target.circuit_breaker.state {
        CircuitState::Open => 2u8,
        CircuitState::HalfOpen => 1,
        CircuitState::Closed => 0,
      };
      if worst_circuit > local_severity {
        target.circuit_breaker.state = worst_state;
      }

      // 合并慢启动: 取最早 start_time
      if let Some(earliest) = earliest_slow_start {
        match target.slow_start.start_time_ms() {
          None => target.slow_start.set_start_time(earliest),
          Some(local_st) if earliest < local_st => target.slow_start.set_start_time(earliest),
          _ => {}
        }
      }

      // 更新 lastActive
      if newest_active > target.last_active_ms {
        target.last_active_ms = newest_active;
      }

      // 重算权重
      target.weight = compute_dynamic_weight(config.base_weight, target, Some(&aggregated));

      // 重建受影响的路由
      for group_id in &config.group_ids {
        runtime.rebuild_context_route_entry(*group_id, &entry.context_key);
      }
    }
  }

  // 5min 聚合快照: 写入 MySQL biz_proxy_context_stats
  pub async fn flush_snapshots_to_mysql(&self) {
    let mut runtime = self.runtime.write().await;
    let now = chrono::Utc::now().naive_utc();

    for state in runtime.proxy_states.values_mut() {
      let stats_5m = state.window_5m.stats();
      if stats_5m.requests == 0 { continue; }

      let am = biz_proxy_context_stats::ActiveModel {
        proxy_id: Set(state.proxy_id),
        context_key: Set(state.context_key.clone()),
        avg_latency_ms: Set(stats_5m.avg_latency_ms as i32),
        success_rate: Set(stats_5m.success_rate),
        request_count: Set(stats_5m.requests as i32),
        circuit_open_count: Set(if state.circuit_breaker.state == CircuitState::Open { 1 } else { 0 }),
        snapshot_time: Set(now),
        ..Default::default()
      };
      if let Err(e) = biz_proxy_context_stats::Entity::insert(am).exec(&self.db).await {
        warn!("写入代理快照失败 [proxy={}, ctx={}]: {e}", state.proxy_id, state.context_key);
      }
    }
  }

  // ========== 5s 运行态刷新（对标 NestJS refreshRuntimeStates，proxy_pool.service.ts:483-522） ==========

  // 每 5s 扫描本实例所有运行态：僵尸 GC + 熔断恢复(open→half_open) + 慢启动权重递增 + 路由重建
  // 纯本实例内存操作（每实例独立 proxyStates），所有实例都必须各自运行，不加分布式锁
  pub async fn refresh_runtime_states(&self) {
    let now = now_ms();
    let mut runtime = self.runtime.write().await;

    // 先收集需处理的 stateKey，避免遍历期间可变借用 self.runtime
    let state_keys: Vec<String> = runtime.proxy_states.keys().cloned().collect();
    // 需要重建路由的 (proxy_id, context_key)
    let mut rebuild_targets: Vec<(i32, String)> = Vec::new();
    // 需要 write-through 到 Redis 的 stateKey（熔断状态变化时其他实例 5s 内感知）
    let mut write_through_keys: Vec<String> = Vec::new();
    // 僵尸态 GC 后需重建路由的 (proxy_id, context_key)
    let mut gc_targets: Vec<(i32, String)> = Vec::new();

    for state_key in &state_keys {
      let (proxy_id, context_key, base_weight) = {
        let state = match runtime.proxy_states.get(state_key) {
          Some(s) => s,
          None => continue,
        };
        let base_weight = match runtime.proxy_configs.get(&state.proxy_id) {
          Some(c) => c.base_weight,
          None => continue, // 配置不存在跳过（对齐 NestJS continue）
        };
        (state.proxy_id, state.context_key.clone(), base_weight)
      };

      // 本地 GC：120s 无活跃的僵尸状态（覆盖 Redis key 已 TTL 过期、SCAN 看不到的情况）
      let last_active = runtime.proxy_states.get(state_key).map(|s| s.last_active_ms).unwrap_or(0);
      if now.saturating_sub(last_active) > 120_000 {
        runtime.remove_proxy_state(state_key);
        gc_targets.push((proxy_id, context_key));
        continue;
      }

      let mut need_rebuild = false;

      let state = match runtime.proxy_states.get_mut(state_key) {
        Some(s) => s,
        None => continue,
      };

      // 熔断恢复检查：open 冷却结束 → half_open
      if state.circuit_breaker.state == CircuitState::Open && state.circuit_breaker.check_half_open() {
        state.weight = compute_dynamic_weight(base_weight, state, None);
        need_rebuild = true;
        write_through_keys.push(state_key.clone());
      }

      // 慢启动权重刷新：活跃期间每 5s 重算权重
      if state.slow_start.is_active() {
        let old_weight = state.weight;
        state.weight = compute_dynamic_weight(base_weight, state, None);
        if state.weight != old_weight { need_rebuild = true; }
      }

      if need_rebuild {
        rebuild_targets.push((proxy_id, context_key));
      }
    }

    // 路由重建（含 GC 后的）
    for (proxy_id, context_key) in gc_targets.iter().chain(rebuild_targets.iter()) {
      runtime.rebuild_context_route_entry(*proxy_id, context_key);
    }

    // 收集 write-through 数据后释放运行态锁，再写 Redis（避免持锁做 IO）
    let write_through: Vec<(i32, String, String)> = write_through_keys.iter()
      .filter_map(|key| runtime.proxy_states.get(key).map(|s| {
        let stats_key = redis_keys::stats(s.proxy_id, &s.context_key);
        (s.proxy_id, stats_key, s.serialize())
      }))
      .collect();
    drop(runtime);

    // 熔断状态变化 write-through 到 Redis（对齐 NestJS writeThroughState）
    self.write_stats_batch(&write_through, SHARD_ID.as_str()).await;
  }

  // ========== 10s ClickHouse 统计 flush（对标 NestJS flushProxyStatsToClickHouse，proxy_pool.service.ts:1744） ==========

  // 每 10s 把本实例请求日志/切换日志缓冲批量写 ClickHouse。各实例 flush 自己的缓冲，不加分布式锁。
  // 日志允许丢失：CH 写入失败仅打印错误并丢弃该批（不回填，避免缓冲无限增长）
  pub async fn flush_proxy_stats_to_clickhouse(&self) {
    let request_batch: Vec<ProxyRequestLogEntry> = {
      let mut buffer = self.request_log_buffer.lock().await;
      std::mem::take(&mut *buffer)
    };
    let switch_batch: Vec<ProxySwitchLogEntry> = {
      let mut buffer = self.switch_log_buffer.lock().await;
      std::mem::take(&mut *buffer)
    };

    if request_batch.is_empty() && switch_batch.is_empty() { return; }

    let client = match self.clickhouse().await {
      Some(c) => c,
      None => return, // 未配置 ClickHouse，跳过（缓冲已 take 清空，避免堆积）
    };

    if !request_batch.is_empty() {
      let rows: Vec<String> = request_batch.iter().map(|e| {
        let event_time = chrono::DateTime::from_timestamp_millis(e.timestamp_ms as i64)
          .map(|t| t.format("%Y-%m-%d %H:%M:%S").to_string())
          .unwrap_or_default();
        serde_json::json!({
          "event_time": event_time,
          "tenant_id": e.tenant_id,
          "proxy_id": e.proxy_id,
          "context_key": e.context_key,
          "success": e.ok,
          "latency_ms": e.latency_ms,
          "error_type": e.error_type,
        }).to_string()
      }).collect();
      let query = format!("INSERT INTO biz_proxy_request_log FORMAT JSONEachRow\n{}", rows.join("\n"));
      // 8s 写超时：CH 卡住时丢弃该批（缓冲已 take 清空），不让后续 flush 停摆
      let insert = client.query(&query)
        .with_setting("async_insert", "1")
        .with_setting("wait_for_async_insert", "0")
        .execute();
      match tokio::time::timeout(std::time::Duration::from_secs(8), insert).await {
        Ok(Ok(())) => {}
        Ok(Err(e)) => error!("代理请求日志 CH flush 失败，丢弃 {} 条: {e}", request_batch.len()),
        Err(_) => error!("代理请求日志 CH flush 超时(8s)，丢弃 {} 条", request_batch.len()),
      }
    }

    if !switch_batch.is_empty() {
      let rows: Vec<String> = switch_batch.iter().map(|e| {
        serde_json::json!({
          "event_time": e.event_time,
          "tenant_id": e.tenant_id,
          "proxy_id_from": e.proxy_id_from,
          "proxy_id_to": e.proxy_id_to,
          "context_key": e.context_key,
          "switch_source": e.switch_source,
          "channel_id": e.channel_id,
          "channel_key_id": e.channel_key_id,
          "reason": e.reason,
          "detail": e.detail,
        }).to_string()
      }).collect();
      let query = format!("INSERT INTO biz_proxy_switch_log FORMAT JSONEachRow\n{}", rows.join("\n"));
      // 8s 写超时：CH 卡住时丢弃该批（缓冲已 take 清空），不让后续 flush 停摆
      let insert = client.query(&query)
        .with_setting("async_insert", "1")
        .with_setting("wait_for_async_insert", "0")
        .execute();
      match tokio::time::timeout(std::time::Duration::from_secs(8), insert).await {
        Ok(Ok(())) => {}
        Ok(Err(e)) => error!("代理切换日志 CH flush 失败，丢弃 {} 条: {e}", switch_batch.len()),
        Err(_) => error!("代理切换日志 CH flush 超时(8s)，丢弃 {} 条", switch_batch.len()),
      }
    }
  }

  // ========== 60s MySQL 主表累计回写（对标 NestJS syncProxyStatsToMySQL，proxy_pool.service.ts:1779） ==========

  // 每分钟把本实例累计增量回写 biz_proxy 主表（total_requests/success_requests/avg_latency_ms）
  // 带分布式锁：多端只一个实例在该周期写。未抢到锁的实例保留自己的 delta，下个周期再尝试
  pub async fn sync_proxy_stats_to_mysql(&self) {
    {
      let delta_map = self.mysql_delta.lock().await;
      if delta_map.is_empty() { return; }
    }

    let lock_key = redis_keys::proxy_main_sync_lock();
    let lock_token = format!("{}:{}", *SHARD_ID, now_ms());
    let acquired: bool = self.redis.set(
      lock_key,
      lock_token.as_str(),
      Some(Expiration::EX(redis_keys::TTL_MAIN_SYNC_LOCK)),
      Some(SetOptions::NX),
      false,
    ).await.unwrap_or(false);
    if !acquired { return; } // 未抢到锁，保留 delta 下周期再写

    self.flush_mysql_delta().await;

    let _: Result<i64, _> = self.redis.eval(
      redis_keys::LUA_RELEASE_LOCK,
      &[lock_key],
      &[lock_token.as_str()],
    ).await;
  }

  // 把累计增量逐 proxy UPDATE 回写 biz_proxy 主表
  // avg_latency_ms 用 EWMA（0.9 旧 + 0.1 新），对齐 NestJS flushMysqlDelta
  async fn flush_mysql_delta(&self) {
    let batch: HashMap<i32, ProxyMysqlDelta> = {
      let mut delta_map = self.mysql_delta.lock().await;
      std::mem::take(&mut *delta_map)
    };
    if batch.is_empty() { return; }

    for (proxy_id, delta) in batch {
      let sample_avg = if delta.requests > 0 { (delta.total_latency_ms / delta.requests as u64) as i64 } else { 0 };
      let sql = "UPDATE biz_proxy SET \
                 total_requests = total_requests + ?, \
                 success_requests = success_requests + ?, \
                 avg_latency_ms = CASE WHEN avg_latency_ms = 0 THEN ? ELSE ROUND(avg_latency_ms * 0.9 + ? * 0.1) END, \
                 update_time = UTC_TIMESTAMP() WHERE id = ?";
      let stmt = Statement::from_sql_and_values(DbBackend::MySql, sql, [
        delta.requests.into(),
        delta.successes.into(),
        sample_avg.into(),
        sample_avg.into(),
        proxy_id.into(),
      ]);
      if let Err(e) = self.db.execute_raw(stmt).await {
        warn!("代理 {proxy_id} MySQL 累计回写失败，回填增量: {e}");
        // 回填增量（合并到当前 map，下周期重试）
        let mut delta_map = self.mysql_delta.lock().await;
        let cur = delta_map.entry(proxy_id).or_default();
        cur.requests += delta.requests;
        cur.successes += delta.successes;
        cur.total_latency_ms += delta.total_latency_ms;
      }
    }
  }

  // ========== 版本漂移检测 ==========

  pub async fn check_version_drift(&self) {
    let remote_ver: u64 = self.redis.get(redis_keys::route_version()).await.unwrap_or(0);
    let local_ver = self.local_version.load(Ordering::Relaxed);
    if remote_ver > local_ver {
      info!("检测到版本漂移 (local={local_ver}, remote={remote_ver})，重新加载配置");
      if let Err(e) = self.load_from_database().await {
        error!("重新加载配置失败: {e}");
        return;
      }
      let mut runtime = self.runtime.write().await;
      runtime.rebuild_all_route_tables();
      self.local_version.store(remote_ver, Ordering::Relaxed);
    }
  }

  // ========== Half-open 分布式探测 (Phase 5.3-5.5) ==========

  // 分布式 probe 获取: 本地 try_acquire_probe + Redis SET NX 双重门控
  pub async fn try_acquire_distributed_probe(&self, proxy_id: i32, context_key: &str) -> bool {
    let state_key = format!("{proxy_id}:{context_key}");
    let mut runtime = self.runtime.write().await;
    let state = match runtime.proxy_states.get_mut(&state_key) {
      Some(s) => s,
      None => return false,
    };

    // 本地门控
    if !state.circuit_breaker.try_acquire_probe() { return false; }

    // Redis SET NX 门控
    let probe_key = format!("{}:probe", redis_keys::stats(proxy_id, context_key));
    let acquired: bool = self.redis.set(
      &probe_key,
      SHARD_ID.as_str(),
      Some(Expiration::EX(120)),
      Some(SetOptions::NX),
      false,
    ).await.unwrap_or(false);

    if acquired { return true; }

    // Redis NX 失败，回滚本地 probe_in_flight
    if let Some(state) = runtime.proxy_states.get_mut(&state_key) {
      state.circuit_breaker.probe_in_flight = false;
    }
    false
  }

  // 释放 probe (仅回滚，不记录结果)
  pub async fn release_probe_only(&self, proxy_id: i32, context_key: &str) {
    let state_key = format!("{proxy_id}:{context_key}");
    let mut runtime = self.runtime.write().await;
    if let Some(state) = runtime.proxy_states.get_mut(&state_key) {
      state.circuit_breaker.probe_in_flight = false;
    }
    drop(runtime);

    // EVAL LUA_RELEASE_LOCK 释放 Redis probe 锁
    let probe_key = format!("{}:probe", redis_keys::stats(proxy_id, context_key));
    let _: Result<i32, _> = self.redis.eval(
      redis_keys::LUA_RELEASE_LOCK,
      &[probe_key.as_str()],
      &[SHARD_ID.as_str()],
    ).await;
  }

  // 续期 probe 锁
  pub async fn renew_probe_lock(&self, proxy_id: i32, context_key: &str) {
    let state_key = format!("{proxy_id}:{context_key}");
    let runtime = self.runtime.read().await;
    let has_probe = runtime.proxy_states.get(&state_key)
      .map(|s| s.circuit_breaker.probe_in_flight)
      .unwrap_or(false);
    drop(runtime);
    if !has_probe { return; }

    let probe_key = format!("{}:probe", redis_keys::stats(proxy_id, context_key));
    let _: Result<i32, _> = self.redis.eval(
      redis_keys::LUA_RENEW_LOCK,
      &[probe_key.as_str()],
      &[SHARD_ID.as_str(), "120000"],
    ).await;
  }

  // ========== 代理选择 (Phase 5.4) ==========

  // 异步选择代理: 含 half-open probe 门控
  // 返回 Option<(proxy_id, url, is_probe)>
  pub async fn select_proxy_async(&self, tenant_id: Option<i32>, group_id: i32, context_key: &str) -> Option<(i32, String, bool)> {
    // 最多重试 3 次
    for _ in 0..3 {
      let selected = {
        let runtime = self.runtime.read().await;
        runtime.select_proxy(tenant_id, group_id, context_key).cloned()
      };
      let wp = match selected {
        Some(wp) => wp,
        None => return None,
      };

      // 检查是否需要 half-open probe
      let state_key = format!("{}:{}", wp.proxy_id, context_key);
      let is_half_open = {
        let mut runtime = self.runtime.write().await;
        if let Some(state) = runtime.proxy_states.get_mut(&state_key) {
          state.circuit_breaker.check_half_open();
          state.circuit_breaker.state == CircuitState::HalfOpen
        } else {
          false
        }
      };

      if is_half_open {
        // 尝试获取分布式 probe
        if self.try_acquire_distributed_probe(wp.proxy_id, context_key).await {
          return Some((wp.proxy_id, wp.url, true));
        }
        // probe 获取失败，重试选择下一个
        continue;
      }

      return Some((wp.proxy_id, wp.url, false));
    }

    // 兜底: 选第一个非 half_open 的代理
    let runtime = self.runtime.read().await;
    let group = runtime.group_configs.get(&group_id)?;
    if tenant_id.is_some_and(|tid| group.tenant_id != tid) { return None; }
    let key = format!("{group_id}:{context_key}");
    if let Some(entry) = runtime.route_table.get(&key) {
      for wp in &entry.proxies {
        if !runtime.proxy_configs.get(&wp.proxy_id).is_some_and(|p| tenant_id.is_none_or(|tid| p.tenant_id == tid)) { continue; }
        let state_key = format!("{}:{}", wp.proxy_id, context_key);
        let is_half_open = runtime.proxy_states.get(&state_key)
          .map(|s| s.circuit_breaker.state == CircuitState::HalfOpen)
          .unwrap_or(false);
        if !is_half_open {
          return Some((wp.proxy_id, wp.url.clone(), false));
        }
      }
    }
    // fallback table
    if let Some(entry) = runtime.fallback_table.get(&group_id) {
      if let Some(wp) = entry.proxies.first() {
        if !runtime.proxy_configs.get(&wp.proxy_id).is_some_and(|p| tenant_id.is_none_or(|tid| p.tenant_id == tid)) { return None; }
        return Some((wp.proxy_id, wp.url.clone(), false));
      }
    }
    None
  }

  // ========== 结果记录 (Phase 5.5) ==========

  pub async fn record_result_async(
    &self,
    proxy_id: i32,
    context_key: &str,
    success: bool,
    latency_ms: u64,
    status_code: Option<u16>,
    is_probe: bool,
  ) {
    // 传输层裁决（对标 NestJS isProxyTransportOk）：收到任何 HTTP 响应即代理已送达=传输成功，
    // 业务 4xx/5xx 归业务侧不降代理权；收不到响应(status_code 为空)才是传输失败
    let transport_ok = success || status_code.is_some();
    let error_type = if transport_ok { "ok" } else { classify_proxy_error_from_status(status_code) };

    let mut runtime = self.runtime.write().await;
    let Some(tenant_id) = runtime.proxy_configs.get(&proxy_id).map(|p| p.tenant_id) else { return; };
    runtime.record_result(proxy_id, context_key, transport_ok, latency_ms, status_code);
    drop(runtime);

    // ClickHouse 请求日志缓冲（本实例内存，10s flush；超上限直接丢弃，对齐 NestJS ring）
    {
      let mut buffer = self.request_log_buffer.lock().await;
      if buffer.len() < REQUEST_LOG_RING_LIMIT {
        buffer.push(ProxyRequestLogEntry {
          timestamp_ms: now_ms(),
          tenant_id,
          proxy_id,
          context_key: context_key.to_string(),
          ok: if transport_ok { 1 } else { 0 },
          latency_ms,
          error_type: error_type.to_string(),
        });
      }
    }

    // MySQL 主表累计增量（successes 按传输层口径，与熔断/权重一致）
    {
      let mut delta_map = self.mysql_delta.lock().await;
      let delta = delta_map.entry(proxy_id).or_default();
      delta.requests += 1;
      if transport_ok { delta.successes += 1; }
      delta.total_latency_ms += latency_ms;
    }

    // half_open 探测完成后释放 Redis probe 锁
    if is_probe {
      let probe_key = format!("{}:probe", redis_keys::stats(proxy_id, context_key));
      let _: Result<i32, _> = self.redis.eval(
        redis_keys::LUA_RELEASE_LOCK,
        &[probe_key.as_str()],
        &[SHARD_ID.as_str()],
      ).await;
    }
  }

  // 记录代理切换事件（纯内存 buffer，10s flush 到 ClickHouse）
  // 对标 NestJS recordProxySwitch。当前 Rust 热路径尚未接入切换事件源，flush 已就绪，待上游补埋点即生效
  pub async fn record_proxy_switch(&self, mut entry: ProxySwitchLogEntry) {
    let runtime = self.runtime.read().await;
    let from = runtime.proxy_configs.get(&entry.proxy_id_from);
    let to = runtime.proxy_configs.get(&entry.proxy_id_to);
    if from.zip(to).is_some_and(|(a, b)| a.tenant_id != b.tenant_id) { return; }
    if let Some(proxy) = from.or(to) { entry.tenant_id = proxy.tenant_id; }
    drop(runtime);
    let mut buffer = self.switch_log_buffer.lock().await;
    if buffer.len() >= SWITCH_LOG_BUFFER_LIMIT { return; }
    buffer.push(entry);
  }

  // ========== 分组写操作分布式锁 ==========

  pub async fn acquire_group_write_lock(&self) -> Result<String, AppError> {
    let lock_token = format!("{}:{}", *SHARD_ID, now_ms());
    let acquired: bool = self.redis.set(
      redis_keys::group_write_lock(),
      lock_token.as_str(),
      Some(Expiration::PX(redis_keys::TTL_GROUP_WRITE_LOCK_MS)),
      Some(SetOptions::NX),
      false,
    ).await.unwrap_or(false);
    if !acquired { return Err(AppError::BadRequest("分组操作正在进行中，请稍后重试".into())); }
    Ok(lock_token)
  }

  pub async fn release_group_write_lock(&self, lock_token: &str) {
    let _: Result<i64, _> = self.redis.eval(
      redis_keys::LUA_RELEASE_LOCK,
      &[redis_keys::group_write_lock()],
      &[lock_token],
    ).await;
  }

  // ========== 到期回退（跨域只读，供 mod_relay sub2api maintenance cron 调用） ==========

  // 已到期且配置了回退的代理（[人工决策-2026-06-14] 对齐 NestJS getExpiredProxies；读内存配置快照，mod_relay 持 Arc<ProxyPoolState> 调用）
  pub async fn get_expired_proxies(&self, now_ms: u64) -> Vec<ExpiredProxyFallback> {
    self.runtime.read().await.get_expired_proxies(now_ms, qadmin_mod_base_tenant::tenant_context::tenant_filter_id())
  }

  // 即将到期代理数（[人工决策-2026-06-14] 对齐 NestJS countExpiringSoon；admin 到期预警用）
  pub async fn count_expiring_soon(&self, now_ms: u64) -> usize {
    self.runtime.read().await.count_expiring_soon(now_ms, qadmin_mod_base_tenant::tenant_context::tenant_filter_id())
  }

  // ========== 健康检查 (Phase 6.2-6.3) ==========

  // 手动健康检查回调: 只在状态真正变化时才同步 Redis + 广播（对齐 NestJS onHealthChanged）
  pub async fn on_health_changed(&self, proxy_id: i32, healthy: bool) {
    let was_healthy = {
      let runtime = self.runtime.read().await;
      match runtime.proxy_configs.get(&proxy_id) {
        Some(config) => config.is_healthy,
        None => return,
      }
    };

    if healthy {
      // 只在 不健康→健康 时触发慢启动 + 路由重建 + 广播
      if !was_healthy {
        let mut runtime = self.runtime.write().await;
        runtime.on_health_changed(proxy_id, true);
        drop(runtime);
        // 只写单个代理 config（避免全量覆写导致回滚其他实例的配置）
        self.sync_single_proxy_config(proxy_id).await;
        self.publish_config_changed().await;
      }
    } else {
      // 不健康路径: 读 DB 最新 failure count，>= 3 且之前健康才触发
      let proxy = match biz_proxy::Entity::find_by_id(proxy_id).one(&self.db).await {
        Ok(Some(p)) => p,
        _ => return,
      };
      if proxy.health_check_failures >= 3 && was_healthy {
        let mut runtime = self.runtime.write().await;
        runtime.on_health_changed(proxy_id, false);
        drop(runtime);
        self.sync_single_proxy_config(proxy_id).await;
        self.publish_config_changed().await;
      }
    }
  }

  // 健康状态变更完整流程: DB + Redis + 广播 (Phase 6.2)
  pub async fn on_health_changed_full(&self, proxy_id: i32, healthy: bool, failure_count: i32) {
    // 健康 -> 不健康: failureCount >= 3 才触发
    if !healthy && failure_count < 3 { return; }

    // DB 更新
    let now = chrono::Utc::now().naive_utc();
    let update_result = biz_proxy::Entity::update_many()
      .col_expr(biz_proxy::Column::IsHealthy, Expr::value(if healthy { 1_i8 } else { 0_i8 }))
      .col_expr(biz_proxy::Column::HealthCheckFailures, Expr::value(if healthy { 0_i32 } else { failure_count }))
      .col_expr(biz_proxy::Column::UpdateTime, Expr::value(now))
      .filter(biz_proxy::Column::Id.eq(proxy_id))
      .exec(&self.db)
      .await;
    if let Err(e) = update_result {
      warn!("更新代理健康状态失败 [proxy={proxy_id}]: {e}");
      return;
    }

    // 更新内存 + 路由表
    let mut runtime = self.runtime.write().await;
    runtime.on_health_changed(proxy_id, healthy);
    drop(runtime);

    // 只写单个代理 config（避免全量覆写导致回滚其他实例的配置）
    self.sync_single_proxy_config(proxy_id).await;
    self.publish_config_changed().await;
  }

  // 分布式健康检查 (Phase 6.3)
  pub async fn try_check_all_proxies(&self, cron_only: bool) -> bool {
    // 分布式锁
    let lock_key = redis_keys::health_check_lock();
    let tenant_id = qadmin_mod_base_tenant::tenant_context::tenant_filter_id();
    let mut disabled = std::collections::HashSet::new();
    if cron_only {
      let configs = match biz_proxy_config::Entity::find()
        .filter(biz_proxy_config::Column::ConfigKey.eq(HEALTH_CHECK_CONFIG_KEY))
        .all(&self.db).await {
        Ok(configs) => configs,
        Err(e) => { error!("读取健康检查配置失败: {e}"); return false; }
      };
      for row in configs {
        if row.config_json.as_ref().and_then(|v| v.get("cronEnabled")).and_then(|v| v.as_bool()) == Some(false) {
          disabled.insert(row.tenant_id);
        }
      }
    }
    let proxies_to_check: Vec<(i32, String)> = {
      let runtime = self.runtime.read().await;
      runtime.proxy_configs.values()
        .filter(|config| config.status == 1)
        .filter(|config| tenant_id.is_none_or(|tid| config.tenant_id == tid))
        .filter(|config| !cron_only || !disabled.contains(&if qadmin_mod_base_tenant::tenant_context::is_enabled() { config.tenant_id } else { 0 }))
        .map(|config| (config.id, config.url.clone())).collect()
    };
    let proxy_count = proxies_to_check.len();
    // 每个代理最多 10s 超时 + 余量, 并发度 10
    let lock_ttl = ((proxy_count / 10 + 1) * 10 + 30).max(60) as i64;

    let lock_token = format!("{}:{}", *SHARD_ID, now_ms());

    let acquired: bool = self.redis.set(
      lock_key,
      lock_token.as_str(),
      Some(Expiration::EX(lock_ttl)),
      Some(SetOptions::NX),
      false,
    ).await.unwrap_or(false);

    if !acquired { return false; }

    info!("开始分布式健康检查 (shard={}, proxies={proxy_count}, lock_ttl={lock_ttl}s)", *SHARD_ID);

    if proxies_to_check.is_empty() {
      let _: Result<i64, _> = self.redis.eval(
        redis_keys::LUA_RELEASE_LOCK,
        &[lock_key],
        &[lock_token.as_str()],
      ).await;
      return true;
    }

    // 读取当前 DB 中的 failure 计数
    let failure_map: HashMap<i32, i32> = {
      let proxy_ids: Vec<i32> = proxies_to_check.iter().map(|(id, _)| *id).collect();
      let models = biz_proxy::Entity::find()
        .filter(biz_proxy::Column::Id.is_in(proxy_ids))
        .all(&self.db)
        .await
        .unwrap_or_default();
      models.into_iter().map(|m| (m.id, m.health_check_failures)).collect()
    };

    // 并发度 10 检查 (JoinSet)
    let semaphore = Arc::new(tokio::sync::Semaphore::new(10));
    let mut join_set = tokio::task::JoinSet::new();

    for (proxy_id, url) in &proxies_to_check {
      let sem = semaphore.clone();
      let url = url.clone();
      let proxy_id = *proxy_id;
      join_set.spawn(async move {
        let _permit = sem.acquire().await;
        let result = ProxyService::do_health_check(&url).await;
        (proxy_id, result)
      });
    }

    let mut healthy_count = 0usize;
    let mut total_checked = 0usize;

    while let Some(join_result) = join_set.join_next().await {
      let (proxy_id, check_result) = match join_result {
        Ok(r) => r,
        Err(_) => continue,
      };
      total_checked += 1;

      let was_healthy = {
        let runtime = self.runtime.read().await;
        runtime.proxy_configs.get(&proxy_id).map(|c| c.is_healthy).unwrap_or(false)
      };

      if check_result.healthy {
        healthy_count += 1;
        if !was_healthy {
          // 不健康 -> 健康
          self.on_health_changed_full(proxy_id, true, 0).await;
        } else {
          // 保持健康，重置 failure count
          let now = chrono::Utc::now().naive_utc();
          let _: Result<_, _> = biz_proxy::Entity::update_many()
            .col_expr(biz_proxy::Column::HealthCheckFailures, Expr::value(0_i32))
            .col_expr(biz_proxy::Column::LastHealthCheck, Expr::value(Some(now)))
            .col_expr(biz_proxy::Column::UpdateTime, Expr::value(now))
            .filter(biz_proxy::Column::Id.eq(proxy_id))
            .exec(&self.db)
            .await;
        }
      } else {
        let current_failures = failure_map.get(&proxy_id).copied().unwrap_or(0);
        let new_failures = current_failures + 1;
        // 更新 DB failure count + last_health_check
        let now = chrono::Utc::now().naive_utc();
        let _: Result<_, _> = biz_proxy::Entity::update_many()
          .col_expr(biz_proxy::Column::HealthCheckFailures, Expr::value(new_failures))
          .col_expr(biz_proxy::Column::LastHealthCheck, Expr::value(Some(now)))
          .col_expr(biz_proxy::Column::UpdateTime, Expr::value(now))
          .filter(biz_proxy::Column::Id.eq(proxy_id))
          .exec(&self.db)
          .await;

        if was_healthy {
          // 健康 -> 不健康: on_health_changed_full 内部判断 >= 3
          self.on_health_changed_full(proxy_id, false, new_failures).await;
        }
      }

      // 记录 health_history
      let history_key = redis_keys::health_history(proxy_id);
      let entry = HealthHistoryEntry {
        time: chrono::Utc::now().to_rfc3339(),
        healthy: check_result.healthy,
        latency_ms: check_result.latency_ms,
        status_code: check_result.status_code,
        error: check_result.error,
        request: check_result.request,
      };
      if let Ok(json) = serde_json::to_string(&entry) {
        let _: Result<(), _> = self.redis.lpush(&history_key, json.as_str()).await;
        let _: Result<(), _> = self.redis.ltrim(&history_key, 0, redis_keys::MAX_HEALTH_HISTORY - 1).await;
        let _: Result<bool, _> = self.redis.expire(&history_key, redis_keys::TTL_HEALTH_HISTORY as i64, None).await;
      }
    }

    info!("健康检查完成: 健康 {healthy_count}/{total_checked}");

    // 释放锁
    let _: Result<i64, _> = self.redis.eval(
      redis_keys::LUA_RELEASE_LOCK,
      &[lock_key],
      &[lock_token.as_str()],
    ).await;
    true
  }

  // 定时健康检查入口 (Phase 6.3)
  pub async fn cron_check_all_proxies(&self) {
    self.try_check_all_proxies(true).await;
  }

  // ========== 启动恢复 ==========

  // 从 Redis 恢复运行态 (Phase 3.6 + Phase 7.1: 多 shard HGETALL 聚合)
  pub async fn restore_runtime_states(&self) -> usize {
    let prefix = redis_keys::STATS_PREFIX;
    let mut restored = 0usize;
    let mut cursor = "0".to_string();
    let now = now_ms();
    let active_threshold = now.saturating_sub(120_000); // 120s 内活跃（对齐 NestJS）

    loop {
      let (next_cursor, keys): (String, Vec<String>) = match self.redis.scan_page(cursor.as_str(), &format!("{prefix}*"), Some(100), None).await {
        Ok(r) => r,
        Err(_) => break,
      };
      cursor = next_cursor;
      let mut index_entries = Vec::new();

      for key in &keys {
        // 跳过 probe 锁 key
        if key.ends_with(":probe") { continue; }

        let suffix = &key[prefix.len()..];
        let colon_idx = match suffix.find(':') {
          Some(i) => i,
          None => continue,
        };
        let proxy_id: i32 = match suffix[..colon_idx].parse() {
          Ok(id) => id,
          Err(_) => continue,
        };
        let context_key = &suffix[colon_idx + 1..];

        // 只恢复已知代理
        {
          let runtime = self.runtime.read().await;
          if !runtime.proxy_configs.contains_key(&proxy_id) { continue; }
        }

        // 尝试 HGETALL，WRONGTYPE 则 DEL 跳过（旧 STRING key 迁移）
        let fields: HashMap<String, String> = match self.redis.hgetall(key).await {
          Ok(f) => f,
          Err(e) => {
            let err_str = format!("{e}");
            if err_str.contains("WRONGTYPE") {
              let _: Result<(), _> = self.redis.del(key).await;
            }
            continue;
          }
        };

        if fields.is_empty() { continue; }

        // 反序列化所有 shard，过滤 30s 内活跃的 (by la field)
        let mut active_states: Vec<ProxyRuntimeState> = Vec::new();
        let mut dead_shards: Vec<String> = Vec::new();

        for (shard_id, json_str) in &fields {
          match ProxyRuntimeState::deserialize(proxy_id, context_key.to_string(), json_str) {
            Some(state) => {
              if state.last_active_ms >= active_threshold {
                active_states.push(state);
              } else {
                dead_shards.push(shard_id.clone());
              }
            }
            None => {
              dead_shards.push(shard_id.clone());
            }
          }
        }

        // 清理死 shard HDEL
        for shard in &dead_shards {
          let _: Result<(), _> = self.redis.hdel(key, shard.as_str()).await;
        }

        if active_states.is_empty() { continue; }

        // 多 shard 聚合
        let merged = if active_states.len() == 1 {
          active_states.into_iter().next().unwrap()
        } else {
          aggregate_shard_states(proxy_id, context_key, active_states)
        };

        let state_key = format!("{proxy_id}:{context_key}");
        let mut runtime = self.runtime.write().await;
        runtime.insert_proxy_state(state_key, merged);
        index_entries.push((proxy_id, key.to_string(), String::new()));
        restored += 1;
      }

      self.write_stats_batch(&index_entries, "").await;

      if cursor == "0" { break; }
    }

    if restored > 0 {
      info!("从 Redis 恢复 {restored} 个代理运行态 (shard={})", *SHARD_ID);
    }
    restored
  }

  // 从 MySQL 快照恢复（冷启动）(Phase 7.2: 回填 window_5m)
  pub async fn restore_from_snapshots(&self) -> usize {
    let sql = "SELECT proxy_id, context_key, avg_latency_ms, success_rate, request_count \
               FROM biz_proxy_context_stats \
               WHERE snapshot_time >= DATE_SUB(UTC_TIMESTAMP(), INTERVAL 1 DAY) \
               ORDER BY snapshot_time DESC";
    let rows = self.db.query_all_raw(Statement::from_string(DbBackend::MySql, sql.to_string()))
      .await
      .unwrap_or_default();

    let mut seen = std::collections::HashSet::new();
    let mut restored = 0usize;
    let mut runtime = self.runtime.write().await;

    for row in &rows {
      let proxy_id: i32 = row.try_get("", "proxy_id").unwrap_or(0);
      let context_key: String = row.try_get("", "context_key").unwrap_or_default();
      let state_key = format!("{proxy_id}:{context_key}");
      if seen.contains(&state_key) { continue; }
      seen.insert(state_key.clone());

      if !runtime.proxy_configs.contains_key(&proxy_id) { continue; }

      let avg_latency_ms: i32 = row.try_get("", "avg_latency_ms").unwrap_or(0);
      let success_rate: f64 = row.try_get("", "success_rate").unwrap_or(1.0);
      let request_count: i32 = row.try_get("", "request_count").unwrap_or(0);

      let base_weight = runtime.proxy_configs.get(&proxy_id).map(|c| c.base_weight).unwrap_or(30);
      let mut state = ProxyRuntimeState::new(proxy_id, context_key);
      state.weight = base_weight;
      // 回填 window_5m
      state.window_5m.inject_snapshot(avg_latency_ms as u64, success_rate, request_count as u32);
      runtime.insert_proxy_state(state_key, state);
      restored += 1;
    }

    if restored > 0 {
      info!("从 MySQL 快照恢复 {restored} 个代理运行态");
    }
    restored
  }

  // 完整初始化流程
  pub async fn initialize(&self) {
    // Step 1: 从 MySQL 加载静态配置
    if let Err(e) = self.load_from_database().await {
      error!("代理池初始化失败: {e}");
      return;
    }

    // Step 2: 确保 Redis 有配置
    if let Err(e) = self.ensure_redis_state().await {
      error!("代理池 Redis 初始化失败: {e}");
    }

    // Step 3: 恢复运行态（优先 Redis，降级 MySQL 快照）
    let restored = self.restore_runtime_states().await;
    if restored == 0 {
      self.restore_from_snapshots().await;
    }

    // Step 4: 重建路由表
    let mut runtime = self.runtime.write().await;
    runtime.rebuild_all_route_tables();
    info!("代理池路由表重建完成");
  }
}

// ========== 多 shard 聚合 (Phase 7.1) ==========

// 聚合多个 shard 的运行态:
// - 取最近活跃 shard 的窗口数据作为基础（bucket 级别跨 shard 合并复杂度高且收益低）
// - 熔断取最严格: Open > HalfOpen > Closed
// - 慢启动取最早 start_time
fn aggregate_shard_states(proxy_id: i32, context_key: &str, states: Vec<ProxyRuntimeState>) -> ProxyRuntimeState {
  if states.len() == 1 {
    let mut s = states.into_iter().next().unwrap();
    s.proxy_id = proxy_id;
    s.context_key = context_key.to_string();
    return s;
  }
  // 熔断取最严格: Open > HalfOpen > Closed
  let worst_circuit = states.iter()
    .map(|s| match s.circuit_breaker.state {
      CircuitState::Open => 2u8,
      CircuitState::HalfOpen => 1,
      CircuitState::Closed => 0,
    })
    .max()
    .unwrap_or(0);
  let worst_state = match worst_circuit {
    2 => CircuitState::Open,
    1 => CircuitState::HalfOpen,
    _ => CircuitState::Closed,
  };
  // 取最活跃的 shard 作为基础（窗口 bucket 级合并复杂度高且收益低）
  let mut result = states.into_iter().max_by_key(|s| s.last_active_ms).unwrap();
  result.proxy_id = proxy_id;
  result.context_key = context_key.to_string();
  result.circuit_breaker.state = worst_state;
  result
}

// 从 group_rel 行构建 groupId -> 去重排序后的 proxyId 列表（seed/reconcile 共用）
fn build_group_proxy_ids(rels: &[biz_proxy_group_rel::Model]) -> HashMap<i32, Vec<i32>> {
  let mut map: HashMap<i32, Vec<i32>> = HashMap::new();
  for rel in rels {
    map.entry(rel.group_id).or_default().push(rel.proxy_id);
  }
  for proxy_ids in map.values_mut() {
    proxy_ids.sort();
    proxy_ids.dedup();
  }
  map
}

// NaiveDateTime(UTC 存储) → epoch ms（[人工决策-2026-06-14] 到期回退时间转 epoch ms 供内存/Redis 对齐 NestJS expiresAtMs）
fn datetime_to_epoch_ms(dt: sea_orm::prelude::DateTime) -> u64 {
  dt.and_utc().timestamp_millis() as u64
}

fn proxy_config_json(proxy: &biz_proxy::Model, group_ids: Vec<i32>) -> serde_json::Value {
  let mut value = serde_json::json!({
    "id": proxy.id,
    "tenantId": proxy.tenant_id,
    "name": proxy.name,
    "url": proxy.url,
    "status": proxy.status,
    "isHealthy": proxy.is_healthy == 1,
    "baseWeight": proxy.base_weight,
    "tier": proxy.tier,
    "groupIds": group_ids,
    "softConcurrencyLimit": proxy.soft_concurrency_limit,
    "hardConcurrencyLimit": proxy.hard_concurrency_limit,
    // [人工决策-2026-06-14] Redis 配置带上到期回退列，对齐 NestJS proxyConfig JSON（供其他后端从 Redis 重建运行态时读取）
    "fallbackMode": proxy.fallback_mode,
    "expiryWarnDays": proxy.expiry_warn_days,
  });
  if let Some(transport_config) = &proxy.transport_config {
    value["transportConfig"] = transport_config.clone();
  }
  if let Some(ms) = proxy.expires_at.map(datetime_to_epoch_ms) {
    value["expiresAtMs"] = serde_json::json!(ms);
  }
  if let Some(backup_proxy_id) = proxy.backup_proxy_id {
    value["backupProxyId"] = serde_json::json!(backup_proxy_id);
  }
  value
}

fn group_config_json(group: &biz_proxy_group::Model) -> serde_json::Value {
  let mut value = serde_json::json!({
    "id": group.id,
    "tenantId": group.tenant_id,
    "name": group.name,
    "description": group.description.clone().unwrap_or_default(),
    "status": group.status,
    "sort": group.sort,
  });
  if let Some(transport_config) = &group.transport_config {
    value["transportConfig"] = transport_config.clone();
  }
  value
}

// ========== 定时器启动 (Phase 6.5) ==========

pub fn start_proxy_pool_timers(state: Arc<ProxyPoolState>, disable_cron: bool) {
  // 始终启动: 5s flush + aggregate
  {
    let s = state.clone();
    tokio::spawn(async move {
      let mut interval = tokio::time::interval(std::time::Duration::from_secs(5));
      loop {
        interval.tick().await;
        s.flush_stats_to_redis().await;
        s.aggregate_remote_shards().await;
      }
    });
  }

  // 始终启动: 5s 运行态刷新（熔断恢复/慢启动权重/路由重建，纯本实例内存，不加锁，对标 NestJS refreshRuntimeStates）
  {
    let s = state.clone();
    tokio::spawn(async move {
      let mut interval = tokio::time::interval(std::time::Duration::from_secs(5));
      loop {
        interval.tick().await;
        s.refresh_runtime_states().await;
      }
    });
  }

  // 始终启动: 10s ClickHouse 统计 flush（各实例 flush 自己缓冲，日志允许丢失，不加锁，对标 NestJS flushProxyStatsToClickHouse）
  {
    let s = state.clone();
    tokio::spawn(async move {
      let mut interval = tokio::time::interval(std::time::Duration::from_secs(10));
      loop {
        interval.tick().await;
        s.flush_proxy_stats_to_clickhouse().await;
      }
    });
  }

  // 始终启动: 60s 版本漂移检测
  {
    let s = state.clone();
    tokio::spawn(async move {
      let mut interval = tokio::time::interval(std::time::Duration::from_secs(60));
      loop {
        interval.tick().await;
        s.check_version_drift().await;
      }
    });
  }

  if !disable_cron {
    // 60s biz_proxy 主表累计统计回写（分布式锁，多端只一个实例写，对标 NestJS syncProxyStatsToMySQL @:30）
    {
      let s = state.clone();
      tokio::spawn(async move {
        let mut interval = tokio::time::interval(std::time::Duration::from_secs(60));
        loop {
          interval.tick().await;
          s.sync_proxy_stats_to_mysql().await;
        }
      });
    }

    // 5min 聚合快照到 MySQL（全局分布式锁，多端只一个实例写，对标 NestJS withLock('qadmin:proxy:mysql_sync', 30s)）
    {
      let s = state.clone();
      tokio::spawn(async move {
        let mut interval = tokio::time::interval(std::time::Duration::from_secs(300));
        loop {
          interval.tick().await;
          let lock_key = redis_keys::proxy_mysql_sync_lock();
          let lock_token = format!("{}:{}", *SHARD_ID, now_ms());
          let acquired: bool = s.redis.set(
            lock_key,
            lock_token.as_str(),
            Some(Expiration::EX(30)),
            Some(SetOptions::NX),
            false,
          ).await.unwrap_or(false);
          if !acquired { continue; }
          s.flush_snapshots_to_mysql().await;
          let _: Result<i64, _> = s.redis.eval(
            redis_keys::LUA_RELEASE_LOCK,
            &[lock_key],
            &[lock_token.as_str()],
          ).await;
        }
      });
    }

    // 2min 健康检查
    {
      let s = state.clone();
      tokio::spawn(async move {
        let mut interval = tokio::time::interval(std::time::Duration::from_secs(120));
        loop {
          interval.tick().await;
          s.cron_check_all_proxies().await;
        }
      });
    }
  }

  let cron_desc = if disable_cron { "cron 已禁用" } else { "60s 主表回写 / 5min 快照 / 2min 健康检查" };
  info!("代理池定时器启动（5s Redis flush + 运行态刷新 / 10s CH 统计 / 60s 版本检测 / {cron_desc}）");
}

// ========== 配置变更 Pub/Sub 订阅 (Phase 4.3) ==========

// 订阅 qadmin:proxy:config-changed 频道，配置变更时实时重建路由表
// 与 60s 版本漂移检测互补: pub/sub 实时响应，轮询兜底丢消息场景
pub fn start_config_subscriber(state: Arc<ProxyPoolState>, redis: fred::clients::Pool) {
  use fred::prelude::*;

  tokio::spawn(async move {
    // 创建独立的订阅客户端（pub/sub 模式下连接不能复用给普通命令）
    let config = redis.client_config();
    let subscriber = fred::clients::SubscriberClient::new(config, None, None, None);
    if let Err(e) = subscriber.init().await {
      error!("代理池 pub/sub 客户端初始化失败: {e}");
      return;
    }

    let mut message_rx = subscriber.message_rx();
    let channel = redis_keys::config_changed_channel();

    if let Err(e) = subscriber.subscribe(channel).await {
      error!("订阅 {channel} 失败: {e}");
      return;
    }
    info!("代理池 Redis pub/sub 订阅 {channel} 启动");

    while let Ok(message) = message_rx.recv().await {
      let msg_channel: String = message.channel.to_string();
      if msg_channel != channel { continue; }

      let remote_ver: u64 = message.value.convert().unwrap_or(0);
      let local_ver = state.local_version.load(Ordering::Relaxed);
      if remote_ver <= local_ver { continue; }

      info!("收到代理池配置变更通知 (remote={remote_ver}, local={local_ver})");
      // 从 Redis 重建 L1（禁止盲刷 MySQL：事件先于 DB 可见时会读回旧态，违反跨端事件语义判例）
      // 对齐 NestJS proxy_pool.service.ts:390-400 handleConfigChanged → reloadFromRedis
      if let Err(e) = state.reload_from_redis().await {
        error!("从 Redis 重新加载配置失败: {e}");
        continue;
      }
      let mut runtime = state.runtime.write().await;
      runtime.rebuild_all_route_tables();
      drop(runtime);
      state.local_version.store(remote_ver, Ordering::Relaxed);
    }

    error!("代理池 pub/sub 消息通道关闭，将依赖 60s 版本漂移检测兜底");
  });
}

// ========== TLS 指纹配置版本同步 ==========
// 对标 NestJS: tls_fingerprint.service.ts (reloadCache / subscribeChanges / syncVersion)
// 多 worker/多后端共享 biz_tls_fingerprint_profile + qadmin:tls_fp:version，
// 改了 TLS 指纹配置后通过 version key + Pub/Sub 让各实例 L1 缓存追平。

// TLS 指纹配置内存缓存（all 含禁用全量 id→profile，enabled 仅 status==1）
// 对齐 NestJS profileCache + enabledProfiles 双结构
struct TlsCacheInner {
  all: HashMap<i32, biz_tls_fingerprint_profile::Model>,
  enabled: Vec<biz_tls_fingerprint_profile::Model>,
}

// TLS 指纹配置共享状态（与代理选择无逻辑耦合，独立 struct 避免污染 ProxyPoolState）
pub struct TlsProfileState {
  cache: RwLock<TlsCacheInner>,
  local_version: AtomicU64,
  redis: fred::clients::Pool,
  db: DatabaseConnection,
}

impl TlsProfileState {
  pub fn new(redis: fred::clients::Pool, db: DatabaseConnection) -> Self {
    Self {
      cache: RwLock::new(TlsCacheInner { all: HashMap::new(), enabled: Vec::new() }),
      local_version: AtomicU64::new(0),
      redis,
      db,
    }
  }

  // 重载缓存：严格按 NestJS reloadCache 顺序——先读版本号再 find，
  // reload 期间发生新变更时 local_version 保持落后，由下次轮询追平，避免漏更新
  pub async fn reload_cache(&self) {
    // unwrap_or(0) 仅用于 Redis key 缺席（运行态可丢，非配置默认值）
    let version: u64 = self.redis.get(redis_keys::tls_fp_version()).await.unwrap_or(0);

    let profiles = match biz_tls_fingerprint_profile::Entity::find().all(&self.db).await {
      Ok(profiles) => profiles,
      Err(e) => {
        error!("加载 TLS 指纹配置失败: {e}");
        return;
      }
    };

    let mut cache = self.cache.write().await;
    cache.all.clear();
    cache.enabled.clear();
    for profile in profiles {
      if profile.status == 1 {
        cache.enabled.push(profile.clone());
      }
      cache.all.insert(profile.id, profile);
    }
    let total = cache.all.len();
    let enabled = cache.enabled.len();
    drop(cache);

    // 最后赋值（用第一步读到的 version，落后语义）
    self.local_version.store(version, Ordering::Relaxed);
    info!("TLS 指纹配置缓存已加载: {total} 个, {enabled} 个启用 (version={version})");
  }

  // 版本轮询兜底：Pub/Sub 丢消息后最迟 60s 由版本号追平（严格大于才重载，只读轮询无锁）
  pub async fn sync_version(&self) {
    let version: u64 = self.redis.get(redis_keys::tls_fp_version()).await.unwrap_or(0);
    if version > self.local_version.load(Ordering::Relaxed) {
      self.reload_cache().await;
    }
  }

  // 初始化：直接重载（不播种，BUILTIN_PROFILES 种子由 NestJS onModuleInit 负责，共库）
  pub async fn initialize(&self) {
    self.reload_cache().await;
  }
}

// 60s 版本轮询兜底定时器（与 Pub/Sub 互补）
// 只读版本轮询，每实例独立维护自己进程内 L1 缓存，从共享 MySQL 各自重建，非有副作用的单例 cron，故无分布式锁
pub fn start_tls_fp_sync_timer(tls_state: Arc<TlsProfileState>) {
  tokio::spawn(async move {
    let mut interval = tokio::time::interval(std::time::Duration::from_secs(60));
    loop {
      interval.tick().await;
      tls_state.sync_version().await;
    }
  });
  info!("TLS 指纹配置同步定时器启动（60s 版本轮询兜底）");
}

// 订阅 qadmin:tls_fp:changed 频道，配置变更时实时重载缓存
// 对齐 NestJS subscribeChanges：收到匹配 channel 的消息后无条件 reload_cache（不比较版本，重复重载幂等无害）
pub fn start_tls_fp_subscriber(tls_state: Arc<TlsProfileState>, redis: fred::clients::Pool) {
  use fred::prelude::*;

  tokio::spawn(async move {
    // 创建独立的订阅客户端（pub/sub 模式下连接不能复用给普通命令）
    let config = redis.client_config();
    let subscriber = fred::clients::SubscriberClient::new(config, None, None, None);
    if let Err(e) = subscriber.init().await {
      error!("TLS 指纹 pub/sub 客户端初始化失败: {e}");
      return;
    }

    let mut message_rx = subscriber.message_rx();
    let channel = redis_keys::tls_fp_changed_channel();

    if let Err(e) = subscriber.subscribe(channel).await {
      error!("订阅 {channel} 失败: {e}");
      return;
    }
    info!("TLS 指纹 Redis pub/sub 订阅 {channel} 启动");

    while let Ok(message) = message_rx.recv().await {
      let msg_channel: String = message.channel.to_string();
      if msg_channel != channel { continue; }

      info!("收到 TLS 指纹配置变更通知，重载缓存");
      tls_state.reload_cache().await;
    }

    error!("TLS 指纹 pub/sub 消息通道关闭，将依赖 60s 版本轮询兜底");
  });
}
