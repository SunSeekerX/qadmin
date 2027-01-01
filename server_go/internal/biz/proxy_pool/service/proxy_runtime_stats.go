package proxyservice

import (
	"fmt"
	"strconv"
	"strings"
	"time"

	"github.com/go-redis/redis/v8"
	"gorm.io/gorm"

	appconfig "server_go/config"
	proxycore "server_go/internal/biz/proxy_pool/core"
	proxymodel "server_go/internal/biz/proxy_pool/model"
	"server_go/internal/biz/proxy_pool/rediskey"
)

// ========== ClickHouse 统计写入 ==========

const maxRequestLogBuffer = 50000
const maxSwitchLogBuffer = 5000

type requestLogEntry struct {
	EventTime  time.Time
	TenantID   int
	ProxyID    int
	ContextKey string
	Success    uint8
	LatencyMs  int64
	ErrorType  string
}

type switchLogEntry struct {
	EventTime    time.Time
	TenantID     int
	ProxyIDFrom  int
	ProxyIDTo    int
	ContextKey   string
	SwitchSource string
	ChannelID    int
	ChannelKeyID int
	Reason       string
	Detail       string
}

// SetStatsChService 注入 ClickHouse 统计服务
func (s *ProxyRuntimeService) SetStatsChService(ch *ProxyStatsChService) {
	s.statsCH = ch
}

// RecordProxySwitch 记录代理切换事件到 ClickHouse 缓冲区
func (s *ProxyRuntimeService) RecordProxySwitch(tenantID, proxyIDFrom, proxyIDTo int, contextKey, switchSource string, channelID, channelKeyID int, reason, detail string) {
	if (proxyIDFrom > 0 && !s.ProxyInTenant(proxyIDFrom, &tenantID)) || (proxyIDTo > 0 && !s.ProxyInTenant(proxyIDTo, &tenantID)) {
		return
	}
	s.switchLogMu.Lock()
	if len(s.switchLogBuffer) < maxSwitchLogBuffer {
		s.switchLogBuffer = append(s.switchLogBuffer, switchLogEntry{
			TenantID:  tenantID,
			EventTime: time.Now().UTC(), ProxyIDFrom: proxyIDFrom, ProxyIDTo: proxyIDTo,
			ContextKey: contextKey, SwitchSource: switchSource,
			ChannelID: channelID, ChannelKeyID: channelKeyID,
			Reason: reason, Detail: detail,
		})
	}
	s.switchLogMu.Unlock()
}

// FlushStatsToClickHouse 定时 flush ring buffer 到 ClickHouse（每 10 秒调用）
func (s *ProxyRuntimeService) FlushStatsToClickHouse() {
	if s.statsCH == nil || !s.statsCH.Enabled() {
		return
	}

	// 交换 request log buffer
	s.requestLogMu.Lock()
	requestBatch := s.requestLogBuffer
	s.requestLogBuffer = nil
	s.requestLogMu.Unlock()

	// 交换 switch log buffer
	s.switchLogMu.Lock()
	switchBatch := s.switchLogBuffer
	s.switchLogBuffer = nil
	s.switchLogMu.Unlock()

	if len(requestBatch) > 0 {
		if err := s.statsCH.InsertRequestLogs(requestBatch); err != nil {
			runtimeLog.Warnf("[ProxyRuntime] flush request logs 失败 (%d 条): %v", len(requestBatch), err)
			s.requestLogMu.Lock()
			remaining := maxRequestLogBuffer - len(s.requestLogBuffer)
			if remaining > len(requestBatch) {
				remaining = len(requestBatch)
			}
			if remaining > 0 {
				refill := make([]requestLogEntry, 0, remaining+len(s.requestLogBuffer))
				refill = append(refill, requestBatch[:remaining]...)
				refill = append(refill, s.requestLogBuffer...)
				s.requestLogBuffer = refill
			}
			s.requestLogMu.Unlock()
		}
	}

	if len(switchBatch) > 0 {
		if err := s.statsCH.InsertSwitchLogs(switchBatch); err != nil {
			runtimeLog.Warnf("[ProxyRuntime] flush switch logs 失败 (%d 条): %v", len(switchBatch), err)
			s.switchLogMu.Lock()
			remaining := maxSwitchLogBuffer - len(s.switchLogBuffer)
			if remaining > len(switchBatch) {
				remaining = len(switchBatch)
			}
			if remaining > 0 {
				refill := make([]switchLogEntry, 0, remaining+len(s.switchLogBuffer))
				refill = append(refill, switchBatch[:remaining]...)
				refill = append(refill, s.switchLogBuffer...)
				s.switchLogBuffer = refill
			}
			s.switchLogMu.Unlock()
		}
	}
}

// ResolveTransportConfig 解析指定代理+分组的有效传输层配置
func (s *ProxyRuntimeService) ResolveTransportConfig(tenantID, proxyID, groupID int) (proxycore.TransportConfig, error) {
	var proxyTC, groupTC *proxycore.TransportConfig
	if proxyID > 0 && !s.ProxyInTenant(proxyID, &tenantID) {
		return proxycore.TransportConfig{}, gorm.ErrRecordNotFound
	}
	if configVal, ok := s.proxyConfigs.Load(proxyID); ok {
		proxyTC = configVal.(*proxycore.ProxyStaticConfig).TransportConfig
	}
	if groupVal, ok := s.groupConfigs.Load(groupID); ok {
		group := groupVal.(*groupConfigEntry)
		if appconfig.C.App.TenantEnable && group.TenantID != tenantID {
			return proxycore.TransportConfig{}, gorm.ErrRecordNotFound
		}
		groupTC = group.TransportConfig
	} else if groupID > 0 {
		return proxycore.TransportConfig{}, gorm.ErrRecordNotFound
	}
	var global *proxycore.TransportConfig
	if !appconfig.C.App.TenantEnable { tenantID = 0 }
	if value, ok := s.tenantTransportConfigs.Load(tenantID); ok {
		global = value.(*proxycore.TransportConfig)
	}
	return proxycore.ResolveTransportConfig(global, groupTC, proxyTC), nil
}


// ========== 统计同步（由 CronManager 调用） ==========

// writeThroughState 立即将单个运行态写入 Redis 分片（对齐 NestJS writeThroughState）
// 用于熔断状态变更等需要即时持久化的场景，不等下一轮 SyncStatsToRedis 的 Phase1
func (s *ProxyRuntimeService) writeThroughState(state *proxycore.ProxyRuntimeState) {
	statsKey := rediskey.ProxyStats(state.ProxyID, state.ContextKey)
	pipe := s.redis.Pipeline()
	pipe.Eval(s.ctx, rediskey.WriteStatsLua, []string{statsKey, rediskey.ProxyStatsKeys(state.ProxyID)}, shardID, state.Serialize(), int64(rediskey.TTLProxyStats/time.Second))
	if _, err := pipe.Exec(s.ctx); err != nil {
		runtimeLog.Errorf("[ProxyRuntime] writeThroughState 写入失败 proxy=%d:%s err=%v", state.ProxyID, state.ContextKey, err)
	}
}

// RefreshRuntimeStates 定时状态刷新：每 5s 扫描所有本地运行态（对齐 NestJS refreshRuntimeStates）
// 1. 本地 GC：120s 无活跃的僵尸状态（覆盖 Redis key 已 TTL 过期、SyncStatsToRedis 的 SCAN 看不到的情况）
// 2. 熔断恢复：open → half_open（cooldown 到期），重算权重 + 写回 Redis + 重建路由（给零流量 idle 代理一次门控半开探测机会）
// 3. 慢启动权重刷新：活跃期间每 5s 重算权重，随时间线性增长
func (s *ProxyRuntimeService) RefreshRuntimeStates() {
	now := time.Now().UnixMilli()
	s.proxyStates.Range(func(key, value interface{}) bool {
		stateKey := key.(string)
		state := value.(*proxycore.ProxyRuntimeState)
		configVal, ok := s.proxyConfigs.Load(state.ProxyID)
		if !ok {
			return true
		}
		config := configVal.(*proxycore.ProxyStaticConfig)

		// 本地 GC：120s 无活跃的僵尸状态
		if now-state.LastActive > 120_000 {
			s.deleteProxyState(stateKey)
			s.statsDirty.Delete(stateKey)
			s.mu.Lock()
			for _, groupID := range config.GroupIDs {
				s.rebuildContextRouteEntry(groupID, state.ContextKey)
			}
			s.mu.Unlock()
			return true
		}

		needRebuild := false

		// 熔断恢复检查：open → half_open
		if state.CircuitBreaker.State == proxycore.CircuitOpen {
			if state.CircuitBreaker.CheckHalfOpen() {
				state.Weight = proxycore.ComputeDynamicWeight(config.BaseWeight, state)
				needRebuild = true
				s.writeThroughState(state)
				runtimeLog.Debugf("[ProxyRuntime] 代理 %d:%s 熔断冷却结束，进入半开状态", state.ProxyID, state.ContextKey)
			}
		}

		// 慢启动权重刷新：活跃期间每 5s 重算权重
		if state.SlowStart.IsActive() {
			oldWeight := state.Weight
			state.Weight = proxycore.ComputeDynamicWeight(config.BaseWeight, state)
			if state.Weight != oldWeight {
				needRebuild = true
			}
		}

		if needRebuild {
			s.statsDirty.Store(stateKey, true)
			s.mu.Lock()
			for _, groupID := range config.GroupIDs {
				s.rebuildContextRouteEntry(groupID, state.ContextKey)
			}
			s.mu.Unlock()
		}
		return true
	})
}

// SyncProxyStatsToMySQL 将 MySQL 增量批量回写 biz_proxy（每分钟第30秒，对齐 NestJS flushMysqlDelta）
// 增量可加：原子摘取整批后清空，失败则回填供下轮重试
func (s *ProxyRuntimeService) SyncProxyStatsToMySQL() {
	s.mysqlDeltaMu.Lock()
	if len(s.mysqlDelta) == 0 {
		s.mysqlDeltaMu.Unlock()
		return
	}
	batch := s.mysqlDelta
	s.mysqlDelta = make(map[int]*mysqlStatDelta)
	s.mysqlDeltaMu.Unlock()

	for proxyID, delta := range batch {
		if delta.requests == 0 {
			continue
		}
		// 整数四舍五入（避免引入 math 依赖），与 NestJS Math.round 一致
		sampleAvg := (delta.totalLatencyMs + delta.requests/2) / delta.requests
		if err := s.db.Exec(
			"UPDATE biz_proxy SET total_requests = total_requests + ?, success_requests = success_requests + ?, "+
				"avg_latency_ms = CASE WHEN avg_latency_ms = 0 THEN ? ELSE ROUND(avg_latency_ms * 0.9 + ? * 0.1) END, "+
				"update_time = UTC_TIMESTAMP() WHERE id = ?",
			delta.requests, delta.successes, sampleAvg, sampleAvg, proxyID,
		).Error; err != nil {
			runtimeLog.Errorf("[ProxyRuntime] 代理 %d MySQL 回写失败，回填增量: %v", proxyID, err)
			// 回填到当前 Map 供下轮重试
			s.mysqlDeltaMu.Lock()
			cur := s.mysqlDelta[proxyID]
			if cur == nil {
				s.mysqlDelta[proxyID] = delta
			} else {
				cur.requests += delta.requests
				cur.successes += delta.successes
				cur.totalLatencyMs += delta.totalLatencyMs
			}
			s.mysqlDeltaMu.Unlock()
		}
	}
}

// SyncStatsToRedis 将脏状态同步到 Redis 并读回所有分片聚合（5 秒周期）
func (s *ProxyRuntimeService) SyncStatsToRedis() {
	// Phase 1: 写 dirty 到 Redis（每个 worker 只写自己的分片 field）
	var dirtyKeys []string
	s.statsDirty.Range(func(key, value interface{}) bool {
		dirtyKeys = append(dirtyKeys, key.(string))
		s.statsDirty.Delete(key)
		return true
	})

	if len(dirtyKeys) > 0 {
		pipe := s.redis.Pipeline()
		for _, stateKey := range dirtyKeys {
			stateVal, ok := s.proxyStates.Load(stateKey)
			if !ok {
				continue
			}
			state := stateVal.(*proxycore.ProxyRuntimeState)
			parts := strings.SplitN(stateKey, ":", 2)
			if len(parts) != 2 {
				continue
			}
			proxyID, err := strconv.Atoi(parts[0])
			if err != nil {
				runtimeLog.Errorf("[ProxyRuntime] 运行态 key 解析失败: stateKey=%s err=%v", stateKey, err)
				continue
			}
			statsKey := rediskey.ProxyStats(proxyID, parts[1])
			pipe.Eval(s.ctx, rediskey.WriteStatsLua, []string{statsKey, rediskey.ProxyStatsKeys(proxyID)}, shardID, state.Serialize(), int64(rediskey.TTLProxyStats/time.Second))
		}
		if _, err := pipe.Exec(s.ctx); err != nil {
			for _, k := range dirtyKeys {
				s.statsDirty.Store(k, true)
			}
			return
		}
	}

	// Phase 2: SCAN Redis 读回所有分片，聚合更新
	now := time.Now().UnixMilli()
	var cursor uint64
	for {
		keys, nextCursor, err := s.redis.Scan(s.ctx, cursor, rediskey.ProxyStatsPattern, 100).Result()
		if err != nil {
			runtimeLog.Errorf("[ProxyRuntime] 扫描 Redis 运行态失败: %v", err)
			break
		}

		// pipeline 批量读回本批 keys
		var validKeys []string
		var validSuffixes []string
		for _, key := range keys {
			suffix := strings.TrimPrefix(key, rediskey.ProxyStatsPrefix)
			if strings.HasSuffix(suffix, rediskey.ProxyStatsProbeSuffix) {
				continue
			}
			idx := strings.Index(suffix, ":")
			if idx < 0 {
				continue
			}
			validKeys = append(validKeys, key)
			validSuffixes = append(validSuffixes, suffix)
		}

		if len(validKeys) == 0 {
			cursor = nextCursor
			if cursor == 0 {
				break
			}
			continue
		}

		readPipe := s.redis.Pipeline()
		for _, key := range validKeys {
			readPipe.HGetAll(s.ctx, key)
		}
		readResults, err := readPipe.Exec(s.ctx)
		if err != nil && len(readResults) == 0 {
			runtimeLog.Errorf("[ProxyRuntime] 批量读取 Redis 运行态失败: %v", err)
			cursor = nextCursor
			if cursor == 0 {
				break
			}
			continue
		}

		for i, suffix := range validSuffixes {
			idx := strings.Index(suffix, ":")
			proxyID, err := strconv.Atoi(suffix[:idx])
			if err != nil {
				runtimeLog.Errorf("[ProxyRuntime] 解析 Redis 运行态 proxyID 失败 suffix=%s err=%v", suffix, err)
				continue
			}
			contextKey := suffix[idx+1:]
			if contextKey == "" {
				runtimeLog.Errorf("[ProxyRuntime] Redis 运行态 contextKey 为空 suffix=%s", suffix)
				continue
			}

			configVal, ok := s.proxyConfigs.Load(proxyID)
			if !ok {
				continue
			}
			config := configVal.(*proxycore.ProxyStaticConfig)

			cmd := readResults[i].(*redis.StringStringMapCmd)
			shardMap, err := cmd.Result()
			if err != nil || len(shardMap) == 0 {
				if err != nil {
					runtimeLog.Errorf("[ProxyRuntime] 读取 Redis 分片失败 key=%s err=%v", validKeys[i], err)
				}
				continue
			}

			// 反序列化活跃分片（30s 内），收集死分片
			var activeStates []*proxycore.ProxyRuntimeState
			var staleFields []string
			for field, jsonVal := range shardMap {
				state, err := proxycore.DeserializeRuntimeState(proxyID, contextKey, jsonVal)
				if err != nil {
					runtimeLog.Errorf("[ProxyRuntime] 反序列化 Redis 运行态分片失败 key=%s field=%s err=%v", validKeys[i], field, err)
					staleFields = append(staleFields, field)
					continue
				}
				if state.LastActive > 0 && now-state.LastActive <= 30_000 {
					activeStates = append(activeStates, state)
				} else {
					staleFields = append(staleFields, field)
				}
			}
			// 清理死 worker 分片
			if len(staleFields) > 0 {
				if err := s.redis.HDel(s.ctx, validKeys[i], staleFields...).Err(); err != nil {
					runtimeLog.Errorf("[ProxyRuntime] 清理死 worker 分片失败 key=%s err=%v", validKeys[i], err)
				}
			}

			stateKey := fmt.Sprintf("%d:%s", proxyID, contextKey)

			if len(activeStates) == 0 {
				// 所有分片无活跃：清本地状态
				if _, loaded := s.proxyStates.LoadAndDelete(stateKey); loaded {
					s.statsDirty.Delete(stateKey)
					for _, groupID := range config.GroupIDs {
						s.rebuildContextRouteEntry(groupID, contextKey)
					}
				}
				continue
			}

			localVal, hasLocal := s.proxyStates.Load(stateKey)
			if !hasLocal {
				// 本 worker 无该 key：取最近活跃分片为基础，聚合
				newest := activeStates[0]
				for _, st := range activeStates[1:] {
					if st.LastActive > newest.LastActive {
						newest = st
					}
				}
				if len(activeStates) > 1 {
					s.mergeShardStates(newest, activeStates, config)
				}
				s.storeProxyState(stateKey, newest)
				for _, groupID := range config.GroupIDs {
					s.rebuildContextRouteEntry(groupID, contextKey)
				}
			} else {
				// 聚合更新本地状态
				local := localVal.(*proxycore.ProxyRuntimeState)
				severity := map[string]int{"closed": 0, "half_open": 1, "open": 2}
				for _, st := range activeStates {
					if severity[string(st.CircuitBreaker.State)] > severity[string(local.CircuitBreaker.State)] {
						local.CircuitBreaker = st.CircuitBreaker
					}
				}
				for _, st := range activeStates {
					rss := st.SlowStart.Serialize()
					lss := local.SlowStart.Serialize()
					if rss.A && (!lss.A || rss.ST < lss.ST) {
						local.SlowStart = st.SlowStart
					}
				}
				// 更新 lastActive（取所有活跃分片中最新的）
				for _, st := range activeStates {
					if st.LastActive > local.LastActive {
						local.LastActive = st.LastActive
					}
				}
				// 权重：基于聚合统计重算
				aggregated := proxycore.AggregateShardStats(activeStates)
				local.Weight = proxycore.ComputeDynamicWeight(config.BaseWeight, local, aggregated)
				for _, groupID := range config.GroupIDs {
					s.rebuildContextRouteEntry(groupID, contextKey)
				}
			}
		}
		cursor = nextCursor
		if cursor == 0 {
			break
		}
	}
}

// mergeShardStates 聚合多分片到 newest（熔断器、慢启动、权重）
func (s *ProxyRuntimeService) mergeShardStates(newest *proxycore.ProxyRuntimeState, activeStates []*proxycore.ProxyRuntimeState, config *proxycore.ProxyStaticConfig) {
	severity := map[string]int{"closed": 0, "half_open": 1, "open": 2}
	for _, st := range activeStates {
		if severity[string(st.CircuitBreaker.State)] > severity[string(newest.CircuitBreaker.State)] {
			newest.CircuitBreaker = st.CircuitBreaker
		}
	}
	for _, st := range activeStates {
		rss := st.SlowStart.Serialize()
		nss := newest.SlowStart.Serialize()
		if rss.A && (!nss.A || rss.ST < nss.ST) {
			newest.SlowStart = st.SlowStart
		}
	}
	aggregated := proxycore.AggregateShardStats(activeStates)
	newest.Weight = proxycore.ComputeDynamicWeight(config.BaseWeight, newest, aggregated)
}

// ========== 统计查询 API ==========

// GetRouteStats 路由表统计
func (s *ProxyRuntimeService) GetRouteStats(tenantID *int) map[string]interface{} {
	contextKeys := make(map[string]bool)
	statesSize := 0
	s.rangeTenantProxies(tenantID, func(key, value interface{}) bool {
		rangeRuntimeIndex(&s.proxyStateKeys, key.(int), &s.proxyStates, func(_, value interface{}) bool {
			state := value.(*proxycore.ProxyRuntimeState)
			statesSize++
			contextKeys[state.ContextKey] = true
			return true
		})
		return true
	})

	routeSize := 0
	fallbackSize := 0
	s.rangeTenantGroups(tenantID, func(key, value interface{}) bool {
		rangeRuntimeIndex(&s.groupRouteKeys, key.(int), &s.routeTable, func(_, _ interface{}) bool { routeSize++; return true })
		if _, ok := s.fallbackTable.Load(key); ok {
			fallbackSize++
		}
		return true
	})

	keys := make([]string, 0, len(contextKeys))
	for k := range contextKeys {
		keys = append(keys, k)
	}

	return map[string]interface{}{
		"workerId":          shardID,
		"version":           s.localVersion.Load(),
		"routeTableSize":    routeSize,
		"fallbackTableSize": fallbackSize,
		"proxyStatesSize":   statesSize,
		"contextKeys":       keys,
	}
}

// GetProxyContextStats 获取代理的 per-context 统计
func (s *ProxyRuntimeService) GetProxyContextStats(proxyID int, tenantID *int) []map[string]interface{} {
	if !s.ProxyInTenant(proxyID, tenantID) {
		return nil
	}
	result := make([]map[string]interface{}, 0)

	rangeRuntimeIndex(&s.proxyStateKeys, proxyID, &s.proxyStates, func(key, value interface{}) bool {
		state := value.(*proxycore.ProxyRuntimeState)
		stats5m := state.Window5m.GetStats()
		result = append(result, map[string]interface{}{
			"contextKey":   state.ContextKey,
			"weight":       state.Weight,
			"successRate":  stats5m.SuccessRate,
			"avgLatencyMs": stats5m.AvgLatency,
			"circuitState": state.CircuitBreaker.State,
			"requests":     stats5m.Requests,
		})
		return true
	})
	return result
}

func (s *ProxyRuntimeService) GetWorkerID() string { return shardID }

func (s *ProxyRuntimeService) ProxyInTenant(proxyID int, tenantID *int) bool {
	value, ok := s.proxyConfigs.Load(proxyID)
	return ok && (tenantID == nil || !appconfig.C.App.TenantEnable || value.(*proxycore.ProxyStaticConfig).TenantID == *tenantID)
}

// loadGlobalTransportConfig 从 DB 重新加载全局传输层配置（Pub/Sub 触发的 reloadFromRedis 调用）
func (s *ProxyRuntimeService) loadGlobalTransportConfig() error {
	var rows []proxymodel.ProxyConfig
	if err := s.db.Where("config_key = ?", "transport").Find(&rows).Error; err != nil {
		return err
	}
	s.tenantTransportConfigs.Range(func(key, value interface{}) bool { s.tenantTransportConfigs.Delete(key); return true })
	for _, row := range rows {
		if parsed := parseTransportConfigFromJSONMap(row.ConfigJSON); parsed != nil {
			s.tenantTransportConfigs.Store(row.TenantID, parsed)
		}
	}
	return nil
}

func (s *ProxyRuntimeService) ReloadTransportConfig(tenantID int, config map[string]interface{}) {
	if parsed := parseTransportConfigFromJSONMap(config); parsed != nil {
		s.tenantTransportConfigs.Store(tenantID, parsed)
	}
	if err := s.syncConfigsToRedis(); err != nil {
		runtimeLog.Errorf("[ProxyRuntime] 重载 transport 配置同步 Redis 失败: %v", err)
		return
	}
	if err := s.publishConfigChanged(); err != nil {
		runtimeLog.Errorf("[ProxyRuntime] 重载 transport 配置发布失败: %v", err)
		return
	}
	s.mu.Lock()
	s.rebuildAllRouteTablesLocked()
	s.mu.Unlock()
}

// GetEnabledProxyConfigs 获取所有启用的代理配置（健康检查用）
func (s *ProxyRuntimeService) GetEnabledProxyConfigs(tenantID *int) []*proxycore.ProxyStaticConfig {
	var configs []*proxycore.ProxyStaticConfig
	s.rangeTenantProxies(tenantID, func(key, value interface{}) bool {
		config := value.(*proxycore.ProxyStaticConfig)
		if (tenantID == nil || !appconfig.C.App.TenantEnable || config.TenantID == *tenantID) && config.Status == proxymodel.ProxyStatusEnabled {
			configs = append(configs, config)
		}
		return true
	})
	return configs
}

// TLSProfileProvider 由 relay 层 HttpPoolService 实现并注入（下层 proxy_pool 定义接口、上层 relay 实现，依赖方向不反转）。
// 让代理 client 与直连池共用同一份 TLS 指纹缓存和版本号，避免重复维护 reload/Pub-Sub/version。
