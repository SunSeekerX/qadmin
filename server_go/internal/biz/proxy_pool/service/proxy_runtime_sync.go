package proxyservice

import (
	"encoding/json"
	"errors"
	"fmt"
	"strconv"
	"strings"
	"time"

	"gorm.io/gorm"

	proxycore "server_go/internal/biz/proxy_pool/core"
	proxymodel "server_go/internal/biz/proxy_pool/model"
	"server_go/internal/biz/proxy_pool/rediskey"
)

// ========== CRUD 后钩子 ==========

// OnProxyChanged 代理创建/更新后调用
func (s *ProxyRuntimeService) OnProxyChanged(proxyID int) error {
	// 记住旧分组，用于重建旧分组路由
	var oldGroupIDs []int
	if oldConfigVal, ok := s.proxyConfigs.Load(proxyID); ok {
		oldGroupIDs = oldConfigVal.(*proxycore.ProxyStaticConfig).GroupIDs
	}

	s.reloadProxyConfig(proxyID)
	if err := s.syncSingleProxyToRedis(proxyID); err != nil {
		return err
	}

	// 同步受影响分组的 GroupMembers 到 Redis（新旧分组都要同步）
	affectedGroups := make(map[int]bool)
	for _, gid := range oldGroupIDs {
		affectedGroups[gid] = true
	}
	if newConfigVal, ok := s.proxyConfigs.Load(proxyID); ok {
		for _, gid := range newConfigVal.(*proxycore.ProxyStaticConfig).GroupIDs {
			affectedGroups[gid] = true
		}
	}
	groupList := make([]int, 0, len(affectedGroups))
	for gid := range affectedGroups {
		groupList = append(groupList, gid)
	}
	s.syncGroupMembersToRedis(groupList)

	if err := s.publishConfigChanged(); err != nil {
		return err
	}

	s.mu.Lock()
	// 重建新分组路由
	s.rebuildProxyRouteEntries(proxyID)
	// 重建旧分组路由（代理已从中移除，路由会被更新）
	newConfigVal, _ := s.proxyConfigs.Load(proxyID)
	newGroupSet := make(map[int]bool)
	if newConfigVal != nil {
		for _, gid := range newConfigVal.(*proxycore.ProxyStaticConfig).GroupIDs {
			newGroupSet[gid] = true
		}
	}
	for _, oldGid := range oldGroupIDs {
		if !newGroupSet[oldGid] {
			s.rebuildFallbackEntryForGroup(oldGid)
			contextKeys := s.collectContextKeys()
			for ctx := range contextKeys {
				s.rebuildContextRouteEntry(oldGid, ctx)
			}
		}
	}
	s.mu.Unlock()
	return nil
}

// OnProxyDeleted 代理删除后调用
func (s *ProxyRuntimeService) OnProxyDeleted(proxyID int) error {
	// 从内存移除静态配置
	configVal, ok := s.proxyConfigs.Load(proxyID)
	if ok {
		config := configVal.(*proxycore.ProxyStaticConfig)
		for _, gid := range config.GroupIDs {
			if pidsVal, ok := s.groupProxyIDs.Load(gid); ok {
				oldPids := pidsVal.(map[int]bool)
				newPids := make(map[int]bool, len(oldPids))
				for k, v := range oldPids {
					if k != proxyID {
						newPids[k] = v
					}
				}
				s.groupProxyIDs.Store(gid, newPids)
			}
		}
	}
	s.deleteProxyConfig(proxyID)

	// 清理运行态 proxyStates 和 statsDirty
	prefix := fmt.Sprintf("%d:", proxyID)
	s.proxyStates.Range(func(key, value interface{}) bool {
		if strings.HasPrefix(key.(string), prefix) {
			s.deleteProxyState(key.(string))
			s.statsDirty.Delete(key)
			// 清理 Redis stats key
			parts := strings.SplitN(key.(string), ":", 2)
			if len(parts) == 2 {
				s.redis.Del(s.ctx, rediskey.ProxyStats(proxyID, parts[1]))
			}
		}
		return true
	})

	if err := s.redis.HDel(s.ctx, rediskey.ProxyConfigs, strconv.Itoa(proxyID)).Err(); err != nil {
		return err
	}
	if err := s.publishConfigChanged(); err != nil {
		return err
	}
	if ok {
		s.mu.Lock()
		s.rebuildAllRouteTablesLocked()
		s.mu.Unlock()
	}
	return nil
}

// OnGroupChanged 分组变更后调用
func (s *ProxyRuntimeService) OnGroupChanged() error {
	if err := s.loadFromDatabase(); err != nil {
		return err
	}
	if err := s.syncConfigsToRedis(); err != nil {
		return err
	}
	if err := s.publishConfigChanged(); err != nil {
		return err
	}
	s.mu.Lock()
	s.rebuildAllRouteTablesLocked()
	s.mu.Unlock()
	return nil
}

func (s *ProxyRuntimeService) reloadProxyConfig(proxyID int) {
	var p proxymodel.ProxyPool
	if err := s.db.First(&p, proxyID).Error; err != nil {
		if !errors.Is(err, gorm.ErrRecordNotFound) {
			runtimeLog.Errorf("[ProxyRuntime] 读取代理配置失败 proxy=%d err=%v", proxyID, err)
		}
		return
	}
	var rels []proxymodel.ProxyGroupRel
	if err := s.db.Where("proxy_id = ?", proxyID).Find(&rels).Error; err != nil {
		runtimeLog.Errorf("[ProxyRuntime] 加载代理分组关联失败 proxy=%d err=%v", proxyID, err)
		return
	}
	newGroupIDs := make([]int, 0, len(rels))
	for _, r := range rels {
		newGroupIDs = append(newGroupIDs, r.GroupID)
	}
	newGroupSet := make(map[int]bool, len(newGroupIDs))
	for _, gid := range newGroupIDs {
		newGroupSet[gid] = true
	}

	// 先从旧分组中移除该代理
	if oldConfigVal, ok := s.proxyConfigs.Load(proxyID); ok {
		oldConfig := oldConfigVal.(*proxycore.ProxyStaticConfig)
		for _, oldGid := range oldConfig.GroupIDs {
			if !newGroupSet[oldGid] {
				// 该代理已从此分组解绑 — copy-on-write
				if pidsVal, ok := s.groupProxyIDs.Load(oldGid); ok {
					oldPids := pidsVal.(map[int]bool)
					newPids := make(map[int]bool, len(oldPids))
					for k, v := range oldPids {
						if k != proxyID {
							newPids[k] = v
						}
					}
					s.groupProxyIDs.Store(oldGid, newPids)
				}
			}
		}
	}

	config := &proxycore.ProxyStaticConfig{
		ID:                   p.ID,
		TenantID:             p.TenantID,
		Name:                 p.Name,
		URL:                  p.URL,
		Status:               p.Status,
		IsHealthy:            p.IsHealthy == 1,
		BaseWeight:           p.BaseWeight,
		Tier:                 p.Tier,
		GroupIDs:             newGroupIDs,
		SoftConcurrencyLimit: p.SoftConcurrencyLimit,
		HardConcurrencyLimit: p.HardConcurrencyLimit,
		TransportConfig:      parseTransportConfigFromJSONMap(p.TransportConfig),
	}
	s.storeProxyConfig(proxyID, config)

	// 更新 groupProxyIDs（添加新分组）
	for _, gid := range newGroupIDs {
		pidsVal, ok := s.groupProxyIDs.Load(gid)
		var newPids map[int]bool
		if ok {
			oldPids := pidsVal.(map[int]bool)
			newPids = make(map[int]bool, len(oldPids)+1)
			for k, v := range oldPids {
				newPids[k] = v
			}
		} else {
			newPids = make(map[int]bool)
		}
		newPids[proxyID] = true
		s.groupProxyIDs.Store(gid, newPids)
	}
}

func (s *ProxyRuntimeService) syncSingleProxyToRedis(proxyID int) error {
	configVal, ok := s.proxyConfigs.Load(proxyID)
	if !ok {
		return nil
	}
	config := configVal.(*proxycore.ProxyStaticConfig)
	b, err := json.Marshal(config)
	if err != nil {
		runtimeLog.Errorf("[ProxyRuntime] 序列化单代理配置失败 proxy=%d err=%v", proxyID, err)
		return err
	}
	return s.redis.HSet(s.ctx, rediskey.ProxyConfigs, strconv.Itoa(proxyID), string(b)).Err()
}

// syncGroupMembersToRedis 同步受影响分组的 ProxyGroupMembers 到 Redis
func (s *ProxyRuntimeService) syncGroupMembersToRedis(groupIDs []int) {
	pipe := s.redis.Pipeline()
	for _, gid := range groupIDs {
		memberKey := rediskey.ProxyGroupMembers(gid)
		pipe.Del(s.ctx, memberKey)
		if pidsVal, ok := s.groupProxyIDs.Load(gid); ok {
			pids := pidsVal.(map[int]bool)
			if len(pids) > 0 {
				members := make([]interface{}, 0, len(pids))
				for pid := range pids {
					members = append(members, strconv.Itoa(pid))
				}
				pipe.SAdd(s.ctx, memberKey, members...)
			}
		}
	}
	if _, err := pipe.Exec(s.ctx); err != nil {
		runtimeLog.Errorf("[ProxyRuntime] 健康变更同步到 Redis 失败: %v", err)
	}
}

// ========== OnHealthChanged ==========

// OnHealthChanged 健康检查结果回调
// OnHealthChanged 健康检查结果回调，返回 true 表示已处理
func (s *ProxyRuntimeService) OnHealthChanged(proxyID int, healthy bool) bool {
	configVal, ok := s.proxyConfigs.Load(proxyID)
	if !ok {
		return false
	}
	config := configVal.(*proxycore.ProxyStaticConfig)

	if healthy {
		config.IsHealthy = true
		// 异步 DB 更新
		go func() {
			if err := s.db.Model(&proxymodel.ProxyPool{}).Where("id = ?", proxyID).Updates(map[string]interface{}{
				"is_healthy":            1,
				"health_check_failures": 0,
				"last_health_check":     time.Now(),
			}).Error; err != nil {
				runtimeLog.Errorf("[ProxyRuntime] 恢复代理健康状态失败 proxy=%d err=%v", proxyID, err)
			}
		}()
		// Redis 同步
		if err := s.syncSingleProxyToRedis(proxyID); err != nil {
			runtimeLog.Errorf("[ProxyRuntime] 健康恢复同步代理配置失败 proxy=%d err=%v", proxyID, err)
			return false
		}
		// 对所有已有 context 启动 slowStart + 重算权重
		s.proxyStates.Range(func(key, value interface{}) bool {
			stateKey := key.(string)
			if strings.HasPrefix(stateKey, fmt.Sprintf("%d:", proxyID)) {
				state := value.(*proxycore.ProxyRuntimeState)
				state.SlowStart.Start()
				state.Weight = proxycore.ComputeDynamicWeight(config.BaseWeight, state)
			}
			return true
		})
		s.mu.Lock()
		s.rebuildProxyRouteEntries(proxyID)
		s.mu.Unlock()
		if err := s.publishConfigChanged(); err != nil {
			runtimeLog.Errorf("[ProxyRuntime] 健康恢复广播失败 proxy=%d err=%v", proxyID, err)
		}
		return true
	}

	// 不健康：累计 failures
	var p proxymodel.ProxyPool
	if err := s.db.First(&p, proxyID).Error; err != nil {
		return false
	}
	failures := p.HealthCheckFailures + 1
	updates := map[string]interface{}{
		"health_check_failures": failures,
		"last_health_check":     time.Now(),
	}
	if failures >= 3 {
		updates["is_healthy"] = 0
		config.IsHealthy = false
	}
	if err := s.db.Model(&proxymodel.ProxyPool{}).Where("id = ?", proxyID).Updates(updates).Error; err != nil {
		runtimeLog.Errorf("[ProxyRuntime] 更新代理健康状态失败 proxy=%d err=%v", proxyID, err)
		return false
	}
	if err := s.syncSingleProxyToRedis(proxyID); err != nil {
		runtimeLog.Errorf("[ProxyRuntime] 健康失败同步代理配置失败 proxy=%d err=%v", proxyID, err)
		return false
	}
	// 保留 proxyStates 不清理，只重建路由
	s.mu.Lock()
	s.rebuildProxyRouteEntries(proxyID)
	s.mu.Unlock()
	if failures >= 3 {
		if err := s.publishConfigChanged(); err != nil {
			runtimeLog.Errorf("[ProxyRuntime] 健康失败广播失败 proxy=%d err=%v", proxyID, err)
		}
	}
	return true
}

