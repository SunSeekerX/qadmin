// TLS 指纹配置版本同步（L1 缓存 + 60s 轮询 + Pub/Sub 订阅）
use std::collections::HashMap;
use std::sync::Arc;
use std::sync::atomic::{AtomicU64, Ordering};

use fred::prelude::*;
use sea_orm::*;
use tokio::sync::RwLock;
use tracing::{error, info};

use crate::entities::biz_tls_fingerprint_profile;
use crate::redis_keys;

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
