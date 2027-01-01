package proxyservice

import (
	"encoding/json"
	"fmt"
	"strconv"
	"strings"
	"time"

	appconfig "server_go/config"
	proxycore "server_go/internal/biz/proxy_pool/core"
	proxymodel "server_go/internal/biz/proxy_pool/model"
	"server_go/internal/biz/proxy_pool/rediskey"
)

// ========== 路由表构建 ==========

// rebuildAllRouteTables 加锁版，外部调用用这个
func (s *ProxyRuntimeService) rebuildAllRouteTables() {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.rebuildAllRouteTablesLocked()
}

// rebuildAllRouteTablesLocked 内部版，调用方已持有 s.mu
func (s *ProxyRuntimeService) rebuildAllRouteTablesLocked() {
	// 清空旧路由表，防止已删除的分组/代理残留
	s.routeTable.Clear()
	s.groupRouteKeys.Clear()
	s.fallbackTable.Clear()

	s.rebuildFallbackTable()
	s.rebuildAllContextRouteTables()
}

func (s *ProxyRuntimeService) rebuildFallbackTable() {
	s.groupProxyIDs.Range(func(key, value interface{}) bool {
		groupID := key.(int)
		s.rebuildFallbackEntryForGroup(groupID)
		return true
	})
}

func (s *ProxyRuntimeService) collectContextKeys() map[string]bool {
	contextKeys := make(map[string]bool)
	s.proxyStates.Range(func(key, value interface{}) bool {
		stateKey := key.(string)
		idx := strings.Index(stateKey, ":")
		if idx >= 0 {
			contextKeys[stateKey[idx+1:]] = true
		}
		return true
	})
	return contextKeys
}

func (s *ProxyRuntimeService) rebuildAllContextRouteTables() {
	contextKeys := s.collectContextKeys()

	s.groupProxyIDs.Range(func(key, value interface{}) bool {
		groupID := key.(int)
		// 检查分组是否启用
		if gcVal, ok := s.groupConfigs.Load(groupID); ok {
			gc := gcVal.(*groupConfigEntry)
			if gc.Status != 1 {
				return true
			}
		}
		for contextKey := range contextKeys {
			s.rebuildContextRouteEntry(groupID, contextKey)
		}
		return true
	})
}

func (s *ProxyRuntimeService) rebuildContextRouteEntry(groupID int, contextKey string) {
	// 检查分组是否启用
	gcVal, exists := s.groupConfigs.Load(groupID)
	if !exists || gcVal.(*groupConfigEntry).Status != 1 {
		routeKey := fmt.Sprintf("%d:%s", groupID, contextKey)
		s.deleteRoute(groupID, routeKey)
		return
	}
	group := gcVal.(*groupConfigEntry)
	pidsVal, ok := s.groupProxyIDs.Load(groupID)
	if !ok {
		routeKey := fmt.Sprintf("%d:%s", groupID, contextKey)
		s.deleteRoute(groupID, routeKey)
		return
	}
	pids := pidsVal.(map[int]bool)
	var proxies []proxycore.WeightedProxy
	for pid := range pids {
		configVal, ok := s.proxyConfigs.Load(pid)
		if !ok {
			continue
		}
		config := configVal.(*proxycore.ProxyStaticConfig)
		if (appconfig.C.App.TenantEnable && config.TenantID != group.TenantID) || config.Status != proxymodel.ProxyStatusEnabled || !config.IsHealthy {
			continue
		}
		stateKey := fmt.Sprintf("%d:%s", pid, contextKey)
		var state *proxycore.ProxyRuntimeState
		if stateVal, ok := s.proxyStates.Load(stateKey); ok {
			state = stateVal.(*proxycore.ProxyRuntimeState)
		}
		wp := proxycore.BuildWeightedProxy(config, state)
		if wp.Weight > 0 {
			proxies = append(proxies, wp)
		}
	}
	routeKey := fmt.Sprintf("%d:%s", groupID, contextKey)
	if len(proxies) > 0 {
		s.storeRoute(groupID, routeKey, proxycore.BuildRouteEntry(proxies))
	} else {
		s.deleteRoute(groupID, routeKey)
	}
}

func (s *ProxyRuntimeService) rebuildProxyRouteEntries(proxyID int) {
	configVal, ok := s.proxyConfigs.Load(proxyID)
	if !ok {
		return
	}
	config := configVal.(*proxycore.ProxyStaticConfig)
	contextKeys := s.collectContextKeys()
	for _, gid := range config.GroupIDs {
		s.rebuildFallbackEntryForGroup(gid)
		for ctx := range contextKeys {
			s.rebuildContextRouteEntry(gid, ctx)
		}
	}
}

func (s *ProxyRuntimeService) rebuildFallbackEntryForGroup(groupID int) {
	// 检查分组是否启用
	gcVal, exists := s.groupConfigs.Load(groupID)
	if !exists || gcVal.(*groupConfigEntry).Status != 1 {
		s.fallbackTable.Delete(groupID)
		return
	}
	group := gcVal.(*groupConfigEntry)
	pidsVal, ok := s.groupProxyIDs.Load(groupID)
	if !ok {
		s.fallbackTable.Delete(groupID)
		return
	}
	pids := pidsVal.(map[int]bool)
	var proxies []proxycore.WeightedProxy
	for pid := range pids {
		configVal, ok := s.proxyConfigs.Load(pid)
		if !ok {
			continue
		}
		config := configVal.(*proxycore.ProxyStaticConfig)
		if (appconfig.C.App.TenantEnable && config.TenantID != group.TenantID) || config.Status != proxymodel.ProxyStatusEnabled || !config.IsHealthy {
			continue
		}
		proxies = append(proxies, proxycore.BuildWeightedProxy(config, nil))
	}
	if len(proxies) > 0 {
		s.fallbackTable.Store(groupID, proxycore.BuildRouteEntry(proxies))
	} else {
		s.fallbackTable.Delete(groupID)
	}
}

// ========== Pub/Sub ==========

func (s *ProxyRuntimeService) subscribePubSub() {
	pubsub := s.redis.Subscribe(s.ctx, rediskey.ProxyConfigChangedChannel)
	defer pubsub.Close()

	ch := pubsub.Channel()
	for {
		select {
		case <-s.ctx.Done():
			return
		case _, ok := <-ch:
			if !ok || s.ctx.Err() != nil {
				return
			}
			s.handleConfigChanged()
		}
	}
}

func (s *ProxyRuntimeService) handleConfigChanged() {
	ver, err := s.redis.Get(s.ctx, rediskey.ProxyRouteVersion).Result()
	if err != nil {
		return
	}
	remoteVersion, err := strconv.ParseInt(ver, 10, 64)
	if err != nil {
		runtimeLog.Errorf("[ProxyRuntime] 解析远端版本失败: ver=%s err=%v", ver, err)
		return
	}
	if remoteVersion <= s.localVersion.Load() {
		return
	}
	if err := s.reloadFromRedis(); err != nil {
		runtimeLog.Errorf("[ProxyRuntime] 从 Redis 重载配置失败: %v", err)
		return
	}
	s.rebuildAllRouteTables()
	s.localVersion.Store(remoteVersion)
	runtimeLog.Infof("[ProxyRuntime] Pub/Sub 触发重建, version=%d", remoteVersion)
	for _, cb := range append([]func(){}, s.configChangedCallbacks...) {
		func() {
			defer func() {
				if r := recover(); r != nil {
					runtimeLog.Errorf("[ProxyRuntime] 配置变更回调 panic: %v", r)
				}
			}()
			cb()
		}()
	}
}

func (s *ProxyRuntimeService) OnConfigChanged(cb func()) {
	if cb == nil {
		return
	}
	s.configChangedCallbacks = append(s.configChangedCallbacks, cb)
}

func (s *ProxyRuntimeService) reloadFromRedis() error {
	// 重载 configs
	configMap, err := s.redis.HGetAll(s.ctx, rediskey.ProxyConfigs).Result()
	if err != nil {
		return err
	}
	// 清空旧数据（Range+Delete 而非整体重赋值，避免与热路径无锁并发读构成数据竞争）
	s.proxyConfigs.Range(func(key, _ interface{}) bool { s.deleteProxyConfig(key.(int)); return true })
	for idStr, jsonStr := range configMap {
		id, err := strconv.Atoi(idStr)
		if err != nil {
			return err
		}
		var config proxycore.ProxyStaticConfig
		if err := json.Unmarshal([]byte(jsonStr), &config); err != nil {
			return err
		}
		s.storeProxyConfig(id, &config)
	}

	// 重载 groups
	groupMap, err := s.redis.HGetAll(s.ctx, rediskey.ProxyGroups).Result()
	if err != nil {
		return err
	}
	s.groupConfigs.Range(func(key, _ interface{}) bool { s.deleteGroupConfig(key.(int)); return true })
	for idStr, jsonStr := range groupMap {
		id, err := strconv.Atoi(idStr)
		if err != nil {
			return err
		}
		var g groupConfigEntry
		if err := json.Unmarshal([]byte(jsonStr), &g); err != nil {
			return err
		}
		s.storeGroupConfig(id, &g)
	}

	// 重载 group members
	s.groupProxyIDs.Range(func(key, _ interface{}) bool { s.groupProxyIDs.Delete(key); return true })
	var groupMembersErr error
	s.groupConfigs.Range(func(key, value interface{}) bool {
		gid := key.(int)
		memberKey := rediskey.ProxyGroupMembers(gid)
		members, err := s.redis.SMembers(s.ctx, memberKey).Result()
		if err != nil {
			groupMembersErr = err
			return false
		}
		pids := make(map[int]bool)
		for _, m := range members {
			pid, err := strconv.Atoi(m)
			if err != nil {
				groupMembersErr = err
				return false
			}
			pids[pid] = true
		}
		s.groupProxyIDs.Store(gid, pids)
		return true
	})
	if groupMembersErr != nil {
		return groupMembersErr
	}
	if err := s.loadGlobalTransportConfig(); err != nil {
		runtimeLog.Warnf("[ProxyRuntime] reloadFromRedis 加载全局 transport config 失败: %v", err)
	}
	return nil
}

func (s *ProxyRuntimeService) publishConfigChangedVersion(version int64) error {
	s.localVersion.Store(version)
	return s.redis.Publish(s.ctx, rediskey.ProxyConfigChangedChannel, strconv.FormatInt(version, 10)).Err()
}

func (s *ProxyRuntimeService) publishConfigChanged() error {
	if err := s.redis.Incr(s.ctx, rediskey.ProxyRouteVersion).Err(); err != nil {
		return err
	}
	ver, err := s.redis.Get(s.ctx, rediskey.ProxyRouteVersion).Result()
	if err != nil {
		return err
	}
	parsedVersion, err := strconv.ParseInt(ver, 10, 64)
	if err != nil {
		return err
	}
	return s.publishConfigChangedVersion(parsedVersion)
}

func (s *ProxyRuntimeService) PublishConfigChanged() {
	if err := s.publishConfigChanged(); err != nil {
		runtimeLog.Errorf("[ProxyRuntime] 手动发布配置变更失败: %v", err)
	}
}

// CheckVersionDrift 版本漂移检查（由 CronManager 5 分钟调用）
func (s *ProxyRuntimeService) CheckVersionDrift() {
	ver, err := s.redis.Get(s.ctx, rediskey.ProxyRouteVersion).Result()
	if err != nil {
		return
	}
	remoteVersion, err := strconv.ParseInt(ver, 10, 64)
	if err != nil {
		runtimeLog.Errorf("[ProxyRuntime] 版本漂移检测解析失败: ver=%s err=%v", ver, err)
		return
	}
	if remoteVersion > s.localVersion.Load() {
		runtimeLog.Infof("[ProxyRuntime] 版本漂移检测: local=%d remote=%d", s.localVersion.Load(), remoteVersion)
		s.handleConfigChanged()
	}
}

// ========== 热路径 API ==========

func (s *ProxyRuntimeService) routeForTenant(tenantID, groupID int, contextKey string) *proxycore.RouteEntry {
	if groupID == 0 {
		var proxies []proxycore.WeightedProxy
		s.rangeTenantProxies(&tenantID, func(key, value interface{}) bool {
			config := value.(*proxycore.ProxyStaticConfig)
			if config.Status != proxymodel.ProxyStatusEnabled || !config.IsHealthy {
				return true
			}
			var state *proxycore.ProxyRuntimeState
			if value, ok := s.proxyStates.Load(fmt.Sprintf("%d:%s", config.ID, contextKey)); ok {
				state = value.(*proxycore.ProxyRuntimeState)
			}
			candidate := proxycore.BuildWeightedProxy(config, state)
			if candidate.Weight > 0 {
				proxies = append(proxies, candidate)
			}
			return true
		})
		if len(proxies) == 0 {
			return nil
		}
		return proxycore.BuildRouteEntry(proxies)
	}
	groupVal, ok := s.groupConfigs.Load(groupID)
	if !ok {
		return nil
	}
	group := groupVal.(*groupConfigEntry)
	if group.Status != 1 || (appconfig.C.App.TenantEnable && group.TenantID != tenantID) {
		return nil
	}
	if entry, ok := s.routeTable.Load(fmt.Sprintf("%d:%s", groupID, contextKey)); ok {
		return entry.(*proxycore.RouteEntry)
	}
	if entry, ok := s.fallbackTable.Load(groupID); ok {
		return entry.(*proxycore.RouteEntry)
	}
	return nil
}

// GetAvailableProxies 获取可用代理列表（按权重降序）
func (s *ProxyRuntimeService) GetAvailableProxies(tenantID, groupID int, contextKey string) []proxycore.ReadonlyProxy {
	s.mu.RLock()
	defer s.mu.RUnlock()
	entry := s.routeForTenant(tenantID, groupID, contextKey)
	if entry == nil {
		return nil
	}

	var result []proxycore.ReadonlyProxy
	hasNonHalfOpen := false
	for _, wp := range entry.Proxies {
		stateKey := fmt.Sprintf("%d:%s", wp.ID, contextKey)
		var state *proxycore.ProxyRuntimeState
		if stateVal, ok := s.proxyStates.Load(stateKey); ok {
			state = stateVal.(*proxycore.ProxyRuntimeState)
		}
		configVal, ok := s.proxyConfigs.Load(wp.ID)
		if !ok {
			continue
		}
		config := configVal.(*proxycore.ProxyStaticConfig)
		if appconfig.C.App.TenantEnable && config.TenantID != tenantID {
			continue
		}
		rp := proxycore.BuildReadonlyProxy(config, state)
		if rp.CircuitState != proxycore.CircuitHalfOpen {
			hasNonHalfOpen = true
		}
		result = append(result, rp)
	}

	// 过滤 half_open，除非全部都是 half_open
	if hasNonHalfOpen {
		filtered := result[:0]
		for _, rp := range result {
			if rp.CircuitState != proxycore.CircuitHalfOpen {
				filtered = append(filtered, rp)
			}
		}
		result = filtered
	}
	return result
}

// SampleProxy O(1) 加权随机选择代理
func (s *ProxyRuntimeService) SampleProxy(tenantID, groupID int, contextKey string) *proxycore.ReadonlyProxy {
	s.mu.RLock()
	defer s.mu.RUnlock()
	entry := s.routeForTenant(tenantID, groupID, contextKey)
	if entry == nil || entry.AliasTable == nil {
		return nil
	}

	// 最多重试 3 次
	for attempt := 0; attempt < 3; attempt++ {
		sampled := entry.AliasTable.Sample()
		if sampled == nil {
			return nil
		}
		configVal, ok := s.proxyConfigs.Load(sampled.ID)
		if !ok {
			continue
		}
		proxyConfig := configVal.(*proxycore.ProxyStaticConfig)
		if appconfig.C.App.TenantEnable && proxyConfig.TenantID != tenantID {
			continue
		}
		stateKey := fmt.Sprintf("%d:%s", sampled.ID, contextKey)
		stateVal, hasState := s.proxyStates.Load(stateKey)
		if !hasState {
			rp := proxycore.BuildReadonlyProxy(proxyConfig, nil)
			s.statsDirty.Store(stateKey, true)
			return &rp
		}
		state := stateVal.(*proxycore.ProxyRuntimeState)
		// half_open 探测门控
		if state.CircuitBreaker.State == proxycore.CircuitHalfOpen {
			if !state.CircuitBreaker.TryAcquireProbe() {
				continue
			}
			// Redis NX 锁
			probeKey := rediskey.ProxyStatsProbe(sampled.ID, contextKey)
			ok, err := s.redis.SetNX(s.ctx, probeKey, shardID, rediskey.TTLProxyProbe).Result()
			if err != nil {
				runtimeLog.Errorf("[ProxyRuntime] 获取探测锁失败 proxy=%d ctx=%s err=%v", sampled.ID, contextKey, err)
				state.CircuitBreaker.ProbeInFlight = false
				continue
			}
			if !ok {
				state.CircuitBreaker.ProbeInFlight = false
				continue
			}
		}
		rp := proxycore.BuildReadonlyProxy(proxyConfig, state)
		s.statsDirty.Store(stateKey, true)
		return &rp
	}

	// 降级：返回第一个非 half_open
	for _, wp := range entry.Proxies {
		stateKey := fmt.Sprintf("%d:%s", wp.ID, contextKey)
		if stateVal, ok := s.proxyStates.Load(stateKey); ok {
			state := stateVal.(*proxycore.ProxyRuntimeState)
			if state.CircuitBreaker.State == proxycore.CircuitHalfOpen {
				continue
			}
		}
		configVal, ok := s.proxyConfigs.Load(wp.ID)
		if !ok {
			continue
		}
		config := configVal.(*proxycore.ProxyStaticConfig)
		if appconfig.C.App.TenantEnable && config.TenantID != tenantID {
			continue
		}
		rp := proxycore.BuildReadonlyProxy(config, nil)
		return &rp
	}
	return nil
}

// GetProxy 直接按 proxyId 获取代理
func (s *ProxyRuntimeService) GetProxy(tenantID, proxyID int, contextKey string) *proxycore.ReadonlyProxy {
	configVal, ok := s.proxyConfigs.Load(proxyID)
	if !ok {
		return nil
	}
	config := configVal.(*proxycore.ProxyStaticConfig)
	if appconfig.C.App.TenantEnable && config.TenantID != tenantID {
		return nil
	}
	stateKey := fmt.Sprintf("%d:%s", proxyID, contextKey)
	var state *proxycore.ProxyRuntimeState
	if stateVal, ok := s.proxyStates.Load(stateKey); ok {
		state = stateVal.(*proxycore.ProxyRuntimeState)
		// half_open 探测门控
		if state.CircuitBreaker.State == proxycore.CircuitHalfOpen {
			if !state.CircuitBreaker.TryAcquireProbe() {
				return nil
			}
			probeKey := rediskey.ProxyStatsProbe(proxyID, contextKey)
			ok, err := s.redis.SetNX(s.ctx, probeKey, shardID, rediskey.TTLProxyProbe).Result()
			if err != nil {
				runtimeLog.Errorf("[ProxyRuntime] 获取探测锁失败 proxy=%d ctx=%s err=%v", proxyID, contextKey, err)
				state.CircuitBreaker.ProbeInFlight = false
				return nil
			}
			if !ok {
				state.CircuitBreaker.ProbeInFlight = false
				return nil
			}
		}
	}
	rp := proxycore.BuildReadonlyProxy(config, state)
	return &rp
}

// RecordResult 记录请求结果（热路径反馈）
func (s *ProxyRuntimeService) RecordResult(proxyID int, contextKey string, success bool, latencyMs int64, statusCode int, errorType string) {
	if !proxycore.ValidateContextKey(contextKey) {
		return
	}
	configVal, ok := s.proxyConfigs.Load(proxyID)
	if !ok {
		return
	}
	config := configVal.(*proxycore.ProxyStaticConfig)

	stateKey := fmt.Sprintf("%d:%s", proxyID, contextKey)
	stateVal, loaded := s.proxyStates.Load(stateKey)
	var state *proxycore.ProxyRuntimeState
	isNew := false
	if !loaded {
		state = proxycore.NewProxyRuntimeState(proxyID, contextKey)
		state.Weight = config.BaseWeight
		s.storeProxyState(stateKey, state)
		isNew = true
	} else {
		state = stateVal.(*proxycore.ProxyRuntimeState)
	}

	oldCircuitState := state.CircuitBreaker.State

	// 传输层裁决：业务流量收到任何 HTTP 响应即代理已送达=成功（业务 4xx/5xx 归业务侧，不降代理权）（对齐 NestJS）
	transportOk := proxycore.IsProxyTransportOk(success, statusCode)
	// 错误分类按传输层口径：传输成功不归代理错误；仅传输失败才分类（connect/timeout/goaway/状态码）
	resolvedErrorType := ""
	if !transportOk {
		resolvedErrorType = errorType
		if resolvedErrorType == "" {
			resolvedErrorType = proxycore.ClassifyProxyErrorFromStatus(statusCode)
		}
	}

	state.Record(transportOk, latencyMs, resolvedErrorType)

	// GOAWAY 不计入监控统计
	if resolvedErrorType == "goaway" {
		if oldCircuitState == proxycore.CircuitHalfOpen {
			probeKey := rediskey.ProxyStatsProbe(proxyID, contextKey)
			s.redis.Eval(s.ctx, rediskey.ReleaseLockLua, []string{probeKey}, shardID)
		}
		return
	}

	// 写入 ClickHouse 缓冲区（ok/et 按传输层口径，业务 4xx/5xx 记为已送达 ok，与熔断/权重一致）
	successUint := uint8(0)
	if transportOk {
		successUint = 1
	}
	et := resolvedErrorType
	if transportOk {
		et = "ok"
	}
	s.requestLogMu.Lock()
	if len(s.requestLogBuffer) < maxRequestLogBuffer {
		s.requestLogBuffer = append(s.requestLogBuffer, requestLogEntry{
			TenantID:  config.TenantID,
			EventTime: time.Now().UTC(), ProxyID: proxyID, ContextKey: contextKey,
			Success: successUint, LatencyMs: latencyMs, ErrorType: et,
		})
	}
	s.requestLogMu.Unlock()

	// MySQL 增量累加（successes 按传输层口径，与熔断/权重一致，避免统计与调度分裂，对齐 NestJS）
	s.mysqlDeltaMu.Lock()
	delta := s.mysqlDelta[proxyID]
	if delta == nil {
		delta = &mysqlStatDelta{}
		s.mysqlDelta[proxyID] = delta
	}
	delta.requests++
	if transportOk {
		delta.successes++
	}
	delta.totalLatencyMs += latencyMs
	s.mysqlDeltaMu.Unlock()

	// 探测锁清理
	if oldCircuitState == proxycore.CircuitHalfOpen {
		probeKey := rediskey.ProxyStatsProbe(proxyID, contextKey)
		s.redis.Eval(s.ctx, rediskey.ReleaseLockLua, []string{probeKey}, shardID)
	}

	// 慢启动：half_open → closed
	if oldCircuitState == proxycore.CircuitHalfOpen && state.CircuitBreaker.State == proxycore.CircuitClosed {
		state.SlowStart.Start()
	}

	// 权重重算
	oldWeight := state.Weight
	state.Weight = proxycore.ComputeDynamicWeight(config.BaseWeight, state)
	s.statsDirty.Store(stateKey, true)

	// 条件路由重建
	needRebuild := isNew
	if !needRebuild && state.CircuitBreaker.State != oldCircuitState {
		needRebuild = true
	}
	if !needRebuild {
		delta := state.Weight - oldWeight
		if delta < 0 {
			delta = -delta
		}
		if delta >= 10 || (oldWeight == 0) != (state.Weight == 0) {
			needRebuild = true
		}
	}
	if needRebuild {
		s.mu.Lock()
		s.rebuildProxyRouteEntries(proxyID)
		s.mu.Unlock()
	}
}

