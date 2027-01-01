// 代理池统计同步与刷盘（Redis 5s HSET/聚合、5s 运行态刷新、10s ClickHouse flush、60s MySQL 主表回写、5min 快照）
use std::collections::HashMap;

use fred::prelude::*;
use sea_orm::*;
use sea_orm::prelude::Expr;
use tracing::{error, info, warn};

use crate::entities::{biz_proxy, biz_proxy_context_stats};
use crate::proxy_pool_core::{
  CircuitState, ProxyMysqlDelta, ProxyRequestLogEntry, ProxyRuntimeState, ProxySwitchLogEntry,
  aggregate_shard_stats, compute_dynamic_weight, now_ms,
};
use crate::proxy_pool_sync::{ProxyPoolState, SHARD_ID};
use crate::redis_keys;

impl ProxyPoolState {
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

  pub(crate) async fn write_stats_batch(&self, entries: &[(i32, String, String)], shard: &str) {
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

}
