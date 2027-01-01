// 代理池后台定时器与配置变更 Pub/Sub 订阅
use std::sync::Arc;
use std::sync::atomic::Ordering;

use fred::prelude::*;
use tracing::{error, info};

use crate::proxy_pool_core::now_ms;
use crate::proxy_pool_sync::{ProxyPoolState, SHARD_ID};
use crate::redis_keys;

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

