package proxyservice

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"os"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"time"

	"github.com/go-redis/redis/v8"
	"gorm.io/gorm"

	appconfig "server_go/config"
	proxycore "server_go/internal/biz/proxy_pool/core"
	proxymodel "server_go/internal/biz/proxy_pool/model"
	"server_go/internal/biz/proxy_pool/rediskey"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
	"server_go/pkg/tlsfingerprint"
)

var runtimeLog = logger.Named("ProxyRuntime")

// shardID 跨实例唯一标识，对齐 NestJS: hostname_instance_pid
var shardID = func() string {
	host, _ := os.Hostname()
	instance := os.Getenv("GO_APP_INSTANCE")
	if instance == "" {
		instance = "0"
	}
	return fmt.Sprintf("%s_%s_%d", host, instance, os.Getpid())
}()

// ProxyRuntimeService 代理池运行态路由服务
type ProxyRuntimeService struct {
	db      *gorm.DB
	redis   *redis.Client
	poolSvc *ProxyPoolService

	// L1 内存缓存
	proxyConfigs   sync.Map // int -> *proxycore.ProxyStaticConfig
	groupProxyIDs  sync.Map // int -> map[int]bool (groupId -> set of proxyId)
	groupConfigs   sync.Map // int -> *groupConfigEntry
	tenantProxyIDs sync.Map // tenantId -> *sync.Map (proxyId set)
	tenantGroupIDs sync.Map // tenantId -> *sync.Map (groupId set)
	proxyStateKeys sync.Map // proxyId -> *sync.Map (stateKey set)
	groupRouteKeys sync.Map // groupId -> *sync.Map (routeKey set)

	// 路由表
	routeTable    sync.Map // string -> *proxycore.RouteEntry  key="groupId:contextKey"
	fallbackTable sync.Map // int -> *proxycore.RouteEntry     key=groupId

	// 运行时状态
	proxyStates sync.Map // string -> *proxycore.ProxyRuntimeState key="proxyId:contextKey"
	statsDirty  sync.Map // string -> bool (set of "proxyId:contextKey")

	// 全局传输层配置
	tenantTransportConfigs sync.Map // int tenantId -> *TransportConfig

	// ClickHouse 统计写入
	statsCH          *ProxyStatsChService
	requestLogMu     sync.Mutex
	requestLogBuffer []requestLogEntry
	switchLogMu      sync.Mutex
	switchLogBuffer  []switchLogEntry

	// MySQL 增量统计累加：每实例各自累加自己处理的流量，定时批量 += 回写 biz_proxy（对齐 NestJS mysqlDelta）
	mysqlDeltaMu sync.Mutex
	mysqlDelta   map[int]*mysqlStatDelta

	configChangedCallbacks []func()

	// 跨 goroutine 访问（Pub/Sub 刷新 / cron 版本漂移检测 / CRUD 同步），用 atomic 防数据竞争
	localVersion atomic.Int64
	mu           sync.RWMutex // 保护路由表重建
	ctx          context.Context
	cancel       context.CancelFunc

	// 代理转发 HTTP client 缓存：按 proxyURL+proxyID+groupID+指纹维度复用，避免每请求新建 transport 导致代理连接零复用
	tlsProvider      TLSProfileProvider
	proxyClientCache sync.Map // string -> *cachedProxyClient
}

type groupConfigEntry struct {
	ID              int                        `json:"id"`
	TenantID        int                        `json:"tenantId"`
	Name            string                     `json:"name"`
	Status          int                        `json:"status"`
	TransportConfig *proxycore.TransportConfig `json:"transportConfig,omitempty"`
}

func addRuntimeIndex(index *sync.Map, ownerID int, key interface{}) {
	keys, _ := index.LoadOrStore(ownerID, &sync.Map{})
	keys.(*sync.Map).Store(key, true)
}

func removeRuntimeIndex(index *sync.Map, ownerID int, key interface{}) {
	if keys, ok := index.Load(ownerID); ok {
		keys.(*sync.Map).Delete(key)
	}
}

func (s *ProxyRuntimeService) storeProxyConfig(id int, config *proxycore.ProxyStaticConfig) {
	if old, ok := s.proxyConfigs.Load(id); ok {
		removeRuntimeIndex(&s.tenantProxyIDs, old.(*proxycore.ProxyStaticConfig).TenantID, id)
	}
	s.proxyConfigs.Store(id, config)
	addRuntimeIndex(&s.tenantProxyIDs, config.TenantID, id)
}

func (s *ProxyRuntimeService) deleteProxyConfig(id int) {
	if old, ok := s.proxyConfigs.LoadAndDelete(id); ok {
		removeRuntimeIndex(&s.tenantProxyIDs, old.(*proxycore.ProxyStaticConfig).TenantID, id)
	}
}

func (s *ProxyRuntimeService) storeGroupConfig(id int, group *groupConfigEntry) {
	if old, ok := s.groupConfigs.Load(id); ok {
		removeRuntimeIndex(&s.tenantGroupIDs, old.(*groupConfigEntry).TenantID, id)
	}
	s.groupConfigs.Store(id, group)
	addRuntimeIndex(&s.tenantGroupIDs, group.TenantID, id)
}

func (s *ProxyRuntimeService) deleteGroupConfig(id int) {
	if old, ok := s.groupConfigs.LoadAndDelete(id); ok {
		removeRuntimeIndex(&s.tenantGroupIDs, old.(*groupConfigEntry).TenantID, id)
	}
}

func (s *ProxyRuntimeService) storeProxyState(key string, state *proxycore.ProxyRuntimeState) {
	s.proxyStates.Store(key, state)
	addRuntimeIndex(&s.proxyStateKeys, state.ProxyID, key)
}

func (s *ProxyRuntimeService) deleteProxyState(key string) {
	if old, ok := s.proxyStates.LoadAndDelete(key); ok {
		removeRuntimeIndex(&s.proxyStateKeys, old.(*proxycore.ProxyRuntimeState).ProxyID, key)
	}
}

func (s *ProxyRuntimeService) storeRoute(groupID int, key string, entry *proxycore.RouteEntry) {
	s.routeTable.Store(key, entry)
	addRuntimeIndex(&s.groupRouteKeys, groupID, key)
}

func (s *ProxyRuntimeService) deleteRoute(groupID int, key string) {
	s.routeTable.Delete(key)
	removeRuntimeIndex(&s.groupRouteKeys, groupID, key)
}

func rangeRuntimeIndex(index *sync.Map, ownerID int, data *sync.Map, fn func(key, value interface{}) bool) {
	if keys, ok := index.Load(ownerID); ok {
		keys.(*sync.Map).Range(func(key, _ interface{}) bool {
			if value, ok := data.Load(key); ok {
				return fn(key, value)
			}
			return true
		})
	}
}

func (s *ProxyRuntimeService) rangeTenantProxies(tenantID *int, fn func(key, value interface{}) bool) {
	if tenantID == nil || !appconfig.C.App.TenantEnable {
		s.proxyConfigs.Range(fn)
		return
	}
	rangeRuntimeIndex(&s.tenantProxyIDs, *tenantID, &s.proxyConfigs, fn)
}

func (s *ProxyRuntimeService) rangeTenantGroups(tenantID *int, fn func(key, value interface{}) bool) {
	if tenantID == nil || !appconfig.C.App.TenantEnable {
		s.groupConfigs.Range(fn)
		return
	}
	rangeRuntimeIndex(&s.tenantGroupIDs, *tenantID, &s.groupConfigs, fn)
}

// parseTransportConfigFromJSONMap 从 types.JSONMap / map[string]interface{} 等解析 TransportConfig
func parseTransportConfigFromJSONMap(jsonMap interface{}) *proxycore.TransportConfig {
	if jsonMap == nil {
		return nil
	}
	data, err := json.Marshal(jsonMap)
	if err != nil {
		return nil
	}
	var tc proxycore.TransportConfig
	if err := json.Unmarshal(data, &tc); err != nil {
		return nil
	}
	return &tc
}

// mysqlStatDelta 单代理的 MySQL 待回写增量（requests/successes 按传输层口径，与熔断/权重一致）
type mysqlStatDelta struct {
	requests       int64
	successes      int64
	totalLatencyMs int64
}

func NewProxyRuntimeService(db *gorm.DB, rds *redis.Client, poolSvc *ProxyPoolService) *ProxyRuntimeService {
	ctx, cancel := context.WithCancel(context.Background())
	return &ProxyRuntimeService{
		db:         db,
		redis:      rds,
		poolSvc:    poolSvc,
		mysqlDelta: make(map[int]*mysqlStatDelta),
		ctx:        ctx,
		cancel:     cancel,
	}
}

// Init 初始化链：DB → Redis → 恢复运行态 → 回灌 binding → 构建路由表 → 订阅 Pub/Sub
func (s *ProxyRuntimeService) Init() {
	if err := s.loadFromDatabase(); err != nil {
		runtimeLog.Errorf("[ProxyRuntime] 初始化加载数据库失败: %v", err)
		return
	}
	if err := s.ensureRedisState(); err != nil {
		runtimeLog.Errorf("[ProxyRuntime] 初始化同步 Redis 配置失败: %v", err)
		return
	}
	if err := s.restoreRuntimeStates(); err != nil {
		runtimeLog.Errorf("[ProxyRuntime] 初始化恢复运行态失败: %v", err)
		return
	}
	s.seedBindingsFromDB()
	s.rebuildAllRouteTables()
	go s.subscribePubSub()
	go s.proxyClientCleanupLoop()
	runtimeLog.Info("[ProxyRuntime] 初始化完成")
}

// seedBindingsFromDB qadmin 无 relay/channel，粘性绑定不适用，故 no-op
func (s *ProxyRuntimeService) seedBindingsFromDB() {}

// Stop 停止 Pub/Sub 订阅
func (s *ProxyRuntimeService) Stop() {
	s.cancel()
}

// BackupBindingsToDB qadmin 无 relay/channel，粘性绑定不适用，故 no-op
func (s *ProxyRuntimeService) BackupBindingsToDB() {}

// ========== 初始化链 ==========

func (s *ProxyRuntimeService) loadFromDatabase() error {
	// 清空旧映射，防止已删除的分组/代理残留
	// 用 Range+Delete 而非整体重赋值：sync.Map 字段重赋值与热路径无锁并发读（GetProxy/RecordResult）构成数据竞争
	s.proxyConfigs.Range(func(key, _ interface{}) bool { s.deleteProxyConfig(key.(int)); return true })
	s.groupConfigs.Range(func(key, _ interface{}) bool { s.deleteGroupConfig(key.(int)); return true })
	s.groupProxyIDs.Range(func(key, _ interface{}) bool { s.groupProxyIDs.Delete(key); return true })

	var proxies []proxymodel.ProxyPool
	if err := s.db.Where("status != ?", proxymodel.ProxyStatusDisabled).Find(&proxies).Error; err != nil {
		return err
	}

	var groups []proxymodel.ProxyGroup
	if err := s.db.Order("sort ASC, id ASC").Find(&groups).Error; err != nil {
		return err
	}

	var rels []proxymodel.ProxyGroupRel
	if err := s.db.Find(&rels).Error; err != nil {
		return err
	}

	// 构建 proxyId -> groupIds 映射
	proxyGroupMap := make(map[int][]int)
	for _, r := range rels {
		proxyGroupMap[r.ProxyID] = append(proxyGroupMap[r.ProxyID], r.GroupID)
	}

	// 构建 groupId -> set<proxyId> 映射
	groupProxyMap := make(map[int]map[int]bool)
	for _, r := range rels {
		if groupProxyMap[r.GroupID] == nil {
			groupProxyMap[r.GroupID] = make(map[int]bool)
		}
		groupProxyMap[r.GroupID][r.ProxyID] = true
	}

	for _, p := range proxies {
		config := &proxycore.ProxyStaticConfig{
			ID:                   p.ID,
			TenantID:             p.TenantID,
			Name:                 p.Name,
			URL:                  p.URL,
			Status:               p.Status,
			IsHealthy:            p.IsHealthy == 1,
			BaseWeight:           p.BaseWeight,
			Tier:                 p.Tier,
			GroupIDs:             proxyGroupMap[p.ID],
			SoftConcurrencyLimit: p.SoftConcurrencyLimit,
			HardConcurrencyLimit: p.HardConcurrencyLimit,
			TransportConfig:      parseTransportConfigFromJSONMap(p.TransportConfig),
		}
		s.storeProxyConfig(p.ID, config)
	}

	for _, g := range groups {
		s.storeGroupConfig(g.ID, &groupConfigEntry{
			ID: g.ID, Name: g.Name, Status: g.Status,
			TenantID:        g.TenantID,
			TransportConfig: parseTransportConfigFromJSONMap(g.TransportConfig),
		})
	}

	// 加载全局 transport config (biz_proxy_config.config_key = 'transport')
	if err := s.loadGlobalTransportConfig(); err != nil {
		return err
	}
	for gid, pids := range groupProxyMap {
		s.groupProxyIDs.Store(gid, pids)
	}

	runtimeLog.Infof("[ProxyRuntime] 从 DB 加载 %d 个代理, %d 个分组", len(proxies), len(groups))
	return nil
}

func (s *ProxyRuntimeService) ensureRedisState() error {
	exists, err := s.redis.Exists(s.ctx, rediskey.ProxyConfigs).Result()
	if err != nil {
		runtimeLog.Warnf("[ProxyRuntime] 检查 Redis 状态失败: %v", err)
		return s.syncConfigsToRedis()
	}
	if exists > 0 {
		ver, err := s.redis.Get(s.ctx, rediskey.ProxyRouteVersion).Result()
		if err != nil && err != redis.Nil {
			runtimeLog.Errorf("[ProxyRuntime] 读取路由版本失败: %v", err)
			return err
		}
		if ver != "" {
			parsedVersion, parseErr := strconv.ParseInt(ver, 10, 64)
			if parseErr != nil {
				runtimeLog.Errorf("[ProxyRuntime] 解析路由版本失败 version=%s err=%v", ver, parseErr)
				return parseErr
			}
			s.localVersion.Store(parsedVersion)
		}
		return nil
	}
	return s.syncConfigsToRedis()
}

// syncConfigsToRedis 增量 reconcile 同步配置到 Redis（不 DEL 共享 key，防止抹掉其他后端数据）
// 分布式锁防止多后端同时 reconcile 互相覆盖
func (s *ProxyRuntimeService) syncConfigsToRedis() error {
	var syncErr error
	lockErr := rds.WithLock(s.ctx, s.redis, rediskey.ProxyReconcileLock, 30*time.Second, func(_ context.Context) error {
		syncErr = s.syncConfigsToRedisInner()
		return syncErr
	})
	if lockErr != nil && lockErr != rds.ErrLockNotAcquired {
		runtimeLog.Warnf("[ProxyRuntime] syncConfigsToRedis 锁执行错误: %v", lockErr)
		return lockErr
	}
	if lockErr == rds.ErrLockNotAcquired {
		runtimeLog.Info("[ProxyRuntime] syncConfigsToRedis 未获取锁，跳过本次同步")
		return nil
	}
	return syncErr
}

func (s *ProxyRuntimeService) syncConfigsToRedisInner() error {
	// 读 pre-version + 快照当前 Redis 状态
	preVersion, preVerErr := s.redis.Get(s.ctx, rediskey.ProxyRouteVersion).Int64()
	if preVerErr != nil && preVerErr != redis.Nil {
		return fmt.Errorf("读取 routeVersion 失败: %w", preVerErr)
	}

	// [人工决策-2026-05-23 14:00:00] 快照读失败就停，不做半成品同步
	existingConfigIds, err := s.redis.HKeys(s.ctx, rediskey.ProxyConfigs).Result()
	if err != nil && err != redis.Nil {
		runtimeLog.Errorf("[ProxyRuntime] 读取 Redis 配置 ID 失败，中止本次同步: %v", err)
		return fmt.Errorf("读取 Redis 配置快照失败: %w", err)
	}
	existingGroupIds, err := s.redis.HKeys(s.ctx, rediskey.ProxyGroups).Result()
	if err != nil && err != redis.Nil {
		runtimeLog.Errorf("[ProxyRuntime] 读取 Redis 分组 ID 失败，中止本次同步: %v", err)
		return fmt.Errorf("读取 Redis 分组快照失败: %w", err)
	}

	// ========== 快照读阶段（只读，不写 Redis） ==========

	// 构建本地期望状态
	localConfigIds := make(map[string]bool)
	configWrites := make(map[string]string) // id -> json
	s.proxyConfigs.Range(func(key, value interface{}) bool {
		id := key.(int)
		idStr := strconv.Itoa(id)
		localConfigIds[idStr] = true
		config := value.(*proxycore.ProxyStaticConfig)
		b, err := json.Marshal(config)
		if err != nil {
			runtimeLog.Errorf("[ProxyRuntime] 序列化代理配置失败 proxy=%d err=%v", id, err)
			return true
		}
		configWrites[idStr] = string(b)
		return true
	})

	localGroupIds := make(map[string]bool)
	groupWrites := make(map[string]string) // id -> json
	s.groupConfigs.Range(func(key, value interface{}) bool {
		id := key.(int)
		idStr := strconv.Itoa(id)
		localGroupIds[idStr] = true
		g := value.(*groupConfigEntry)
		b, err := json.Marshal(g)
		if err != nil {
			runtimeLog.Errorf("[ProxyRuntime] 序列化代理分组失败 group=%d err=%v", id, err)
			return true
		}
		groupWrites[idStr] = string(b)
		return true
	})

	// 扫描 Redis 中存活的 groupMembers key + 读每个分组的现有成员
	memberPrefix := rediskey.ProxyGroupMembersPrefix
	orphanMemberKeys := make([]string, 0) // 孤儿 key（MySQL 不存在的分组）
	var cursor uint64
	for {
		keys, nextCursor, scanErr := s.redis.Scan(s.ctx, cursor, memberPrefix+"*", 100).Result()
		if scanErr != nil {
			runtimeLog.Errorf("[ProxyRuntime] SCAN group members 失败，中止本次同步: %v", scanErr)
			return fmt.Errorf("SCAN group members 快照失败: %w", scanErr)
		}
		for _, key := range keys {
			gidStr := key[len(memberPrefix):]
			if !localGroupIds[gidStr] {
				orphanMemberKeys = append(orphanMemberKeys, key)
			}
		}
		cursor = nextCursor
		if cursor == 0 {
			break
		}
	}

	type memberDiff struct {
		key   string
		toAdd []interface{}
		toRem []interface{}
	}
	var memberDiffs []memberDiff
	var memberReadErr error
	s.groupProxyIDs.Range(func(key, value interface{}) bool {
		gid := key.(int)
		pids := value.(map[int]bool)
		memberKey := rediskey.ProxyGroupMembers(gid)
		existingMembers, smErr := s.redis.SMembers(s.ctx, memberKey).Result()
		if smErr != nil {
			runtimeLog.Errorf("[ProxyRuntime] SMembers %s 失败: %v", memberKey, smErr)
			memberReadErr = smErr
			return false
		}
		desiredMembers := make(map[string]bool, len(pids))
		var toAdd []interface{}
		for pid := range pids {
			ps := strconv.Itoa(pid)
			desiredMembers[ps] = true
			toAdd = append(toAdd, ps)
		}
		var toRem []interface{}
		for _, m := range existingMembers {
			if !desiredMembers[m] {
				toRem = append(toRem, m)
			}
		}
		if len(toAdd) > 0 || len(toRem) > 0 {
			memberDiffs = append(memberDiffs, memberDiff{key: memberKey, toAdd: toAdd, toRem: toRem})
		}
		return true
	})
	if memberReadErr != nil {
		return fmt.Errorf("读取 group members 快照失败: %w", memberReadErr)
	}

	// ========== 写入前版本校验 ==========
	midVersion, midVerErr := s.redis.Get(s.ctx, rediskey.ProxyRouteVersion).Int64()
	if midVerErr != nil && midVerErr != redis.Nil {
		return fmt.Errorf("写入前读取 routeVersion 失败: %w", midVerErr)
	}
	if midVersion != preVersion {
		runtimeLog.Warnf("[ProxyRuntime] reconcile 快照读完后版本已变化 pre=%d mid=%d，放弃本次同步", preVersion, midVersion)
		return nil
	}

	// ========== 原子写入阶段（pipeline 一次性提交） ==========
	pipe := s.redis.Pipeline()

	for idStr, data := range configWrites {
		pipe.HSet(s.ctx, rediskey.ProxyConfigs, idStr, data)
	}
	for _, id := range existingConfigIds {
		if !localConfigIds[id] {
			pipe.HDel(s.ctx, rediskey.ProxyConfigs, id)
		}
	}
	for idStr, data := range groupWrites {
		pipe.HSet(s.ctx, rediskey.ProxyGroups, idStr, data)
	}
	for _, id := range existingGroupIds {
		if !localGroupIds[id] {
			pipe.HDel(s.ctx, rediskey.ProxyGroups, id)
		}
	}
	for _, key := range orphanMemberKeys {
		pipe.Del(s.ctx, key)
	}
	for _, diff := range memberDiffs {
		if len(diff.toRem) > 0 {
			pipe.SRem(s.ctx, diff.key, diff.toRem...)
		}
		if len(diff.toAdd) > 0 {
			pipe.SAdd(s.ctx, diff.key, diff.toAdd...)
		}
	}
	if _, pipeErr := pipe.Exec(s.ctx); pipeErr != nil {
		runtimeLog.Errorf("[ProxyRuntime] 配置增量同步到 Redis 失败: %v", pipeErr)
		return pipeErr
	}

	// CAS INCR version：只在版本仍等于 midVersion 时 INCR（防止覆盖 NestJS 在 pipeline 期间的 CRUD 写入）
	// 如果 CAS 失败（version 已被 NestJS CRUD 改过），说明本次 reconcile 可能覆盖了 NestJS 数据
	// 此时通过 publishConfigChanged 触发所有实例重新同步，自动修复
	casResult, casErr := s.redis.Eval(s.ctx,
		`local v = tonumber(redis.call('GET', KEYS[1]) or '0'); if v == tonumber(ARGV[1]) then redis.call('INCR', KEYS[1]); return 1 end; return 0`,
		[]string{rediskey.ProxyRouteVersion}, midVersion,
	).Int()
	if casErr != nil {
		return fmt.Errorf("CAS INCR Lua 执行失败: %w", casErr)
	}
	// [人工决策-2026-05-23 12:00:00] CAS 失败不重试，从 MySQL 重新加载后完整重建 Redis
	if casResult == 0 {
		runtimeLog.Errorf("[ProxyRuntime] CAS INCR 发现并发写入 (expected=%d)，从 MySQL 完整重建 Redis", midVersion)
		// loadFromDatabase 内部已 Range+Delete 清空旧映射
		if loadErr := s.loadFromDatabase(); loadErr != nil {
			return fmt.Errorf("CAS 失败且 DB 重载失败: %w", loadErr)
		}
		// 完整重写：upsert + 删除 Redis 中 MySQL 已不存在的旧 key + groupMembers + 孤儿清理
		fixExistingConfigs, fixConfErr := s.redis.HKeys(s.ctx, rediskey.ProxyConfigs).Result()
		if fixConfErr != nil && fixConfErr != redis.Nil {
			return fmt.Errorf("CAS 修复读取 Redis configs 失败: %w", fixConfErr)
		}
		fixExistingGroups, fixGrpErr := s.redis.HKeys(s.ctx, rediskey.ProxyGroups).Result()
		if fixGrpErr != nil && fixGrpErr != redis.Nil {
			return fmt.Errorf("CAS 修复读取 Redis groups 失败: %w", fixGrpErr)
		}
		fixPipe := s.redis.Pipeline()
		fixLocalConfigIds := make(map[string]bool)
		fixLocalGroupIds := make(map[string]bool)
		s.proxyConfigs.Range(func(key, value interface{}) bool {
			idStr := strconv.Itoa(key.(int))
			fixLocalConfigIds[idStr] = true
			config := value.(*proxycore.ProxyStaticConfig)
			b, _ := json.Marshal(config)
			fixPipe.HSet(s.ctx, rediskey.ProxyConfigs, idStr, string(b))
			return true
		})
		for _, id := range fixExistingConfigs {
			if !fixLocalConfigIds[id] {
				fixPipe.HDel(s.ctx, rediskey.ProxyConfigs, id)
			}
		}
		s.groupConfigs.Range(func(key, value interface{}) bool {
			id := key.(int)
			idStr := strconv.Itoa(id)
			fixLocalGroupIds[idStr] = true
			g := value.(*groupConfigEntry)
			b, _ := json.Marshal(g)
			fixPipe.HSet(s.ctx, rediskey.ProxyGroups, idStr, string(b))
			return true
		})
		for _, id := range fixExistingGroups {
			if !fixLocalGroupIds[id] {
				fixPipe.HDel(s.ctx, rediskey.ProxyGroups, id)
			}
		}
		s.groupProxyIDs.Range(func(key, value interface{}) bool {
			gid := key.(int)
			pids := value.(map[int]bool)
			memberKey := rediskey.ProxyGroupMembers(gid)
			fixPipe.Del(s.ctx, memberKey)
			if len(pids) > 0 {
				members := make([]interface{}, 0, len(pids))
				for pid := range pids {
					members = append(members, strconv.Itoa(pid))
				}
				fixPipe.SAdd(s.ctx, memberKey, members...)
			}
			return true
		})
		// 清理孤儿 groupMembers key
		var fixCursor uint64
		fixMemberPrefix := rediskey.ProxyGroupMembersPrefix
		for {
			keys, next, scanErr := s.redis.Scan(s.ctx, fixCursor, fixMemberPrefix+"*", 100).Result()
			if scanErr != nil {
				return fmt.Errorf("CAS 修复 SCAN group members 失败: %w", scanErr)
			}
			for _, key := range keys {
				gidStr := key[len(fixMemberPrefix):]
				if !fixLocalGroupIds[gidStr] {
					fixPipe.Del(s.ctx, key)
				}
			}
			fixCursor = next
			if fixCursor == 0 {
				break
			}
		}
		// [已知限制] Redis pipeline 不支持跨 key 原子 CAS。fixPipe.Exec 期间的并发写入会被覆盖
		// 第二次 CAS 检测到覆盖后不更新 localVersion，5s version drift 触发重新同步修复
		// 代理配置变更是管理员操作（一天几次），5s 窗口可接受
		fixPreVer, fixPreVerErr := s.redis.Get(s.ctx, rediskey.ProxyRouteVersion).Int64()
		if fixPreVerErr != nil && fixPreVerErr != redis.Nil {
			return fmt.Errorf("CAS 修复读取 routeVersion 失败: %w", fixPreVerErr)
		}
		if _, fixErr := fixPipe.Exec(s.ctx); fixErr != nil {
			return fmt.Errorf("CAS 修复完整写入失败: %w", fixErr)
		}
		// 修复路径也用 CAS INCR，如果修复期间有并发写入则放弃（version drift 5s 兜底）
		fixCasResult, fixCasErr := s.redis.Eval(s.ctx,
			`local v = tonumber(redis.call('GET', KEYS[1]) or '0'); if v == tonumber(ARGV[1]) then redis.call('INCR', KEYS[1]); return 1 end; return 0`,
			[]string{rediskey.ProxyRouteVersion}, fixPreVer,
		).Int()
		if fixCasErr != nil {
			return fmt.Errorf("CAS 修复路径 Lua 执行失败: %w", fixCasErr)
		}
		if fixCasResult == 0 {
			// 不更新 localVersion → version drift 5s 后会检测到不一致并触发重新同步
			runtimeLog.Warnf("[ProxyRuntime] CAS 修复路径再次并发冲突，不更新 localVersion（version drift 5s 兜底）")
			return nil
		}
		runtimeLog.Info("[ProxyRuntime] CAS 修复完成，已从 MySQL 完整重建 Redis")
		// 修复后重建本实例路由表 + 广播已生效的新版本（不再额外 INCR）
		s.mu.Lock()
		s.rebuildAllRouteTablesLocked()
		s.mu.Unlock()
		if err := s.publishConfigChangedVersion(fixPreVer + 1); err != nil {
			return fmt.Errorf("CAS 修复路径发布配置变更失败: %w", err)
		}
	}

	ver, err := s.redis.Get(s.ctx, rediskey.ProxyRouteVersion).Result()
	if err != nil && err != redis.Nil {
		runtimeLog.Errorf("[ProxyRuntime] 读取最新路由版本失败: %v", err)
		return err
	}
	if ver != "" {
		parsedVersion, parseErr := strconv.ParseInt(ver, 10, 64)
		if parseErr != nil {
			runtimeLog.Errorf("[ProxyRuntime] 解析最新路由版本失败 version=%s err=%v", ver, parseErr)
			return parseErr
		}
		s.localVersion.Store(parsedVersion)
	}
	runtimeLog.Infof("[ProxyRuntime] 配置已增量同步到 Redis, version=%d", s.localVersion.Load())
	return nil
}

func (s *ProxyRuntimeService) restoreRuntimeStates() error {
	restored := 0
	var cursor uint64
	pattern := rediskey.ProxyStatsPattern
	now := time.Now().UnixMilli()
	for {
		keys, nextCursor, err := s.redis.Scan(s.ctx, cursor, pattern, 100).Result()
		if err != nil {
			return err
		}
		for _, key := range keys {
			parts := strings.TrimPrefix(key, rediskey.ProxyStatsPrefix)
			idx := strings.Index(parts, ":")
			if idx < 0 {
				runtimeLog.Errorf("[ProxyRuntime] 解析代理统计 key 失败 key=%s", key)
				continue
			}
			proxyID, err := strconv.Atoi(parts[:idx])
			if err != nil {
				runtimeLog.Errorf("[ProxyRuntime] 解析代理统计 proxyID 失败 key=%s err=%v", key, err)
				continue
			}
			contextKey := parts[idx+1:]
			if contextKey == "" || strings.HasSuffix(key, rediskey.ProxyStatsProbeSuffix) {
				continue
			}
			shardMap, err := s.redis.HGetAll(s.ctx, key).Result()
			if err != nil {
				return err
			}
			if len(shardMap) == 0 {
				continue
			}
			// 反序列化所有分片，启动时放宽到 2 分钟（la=0 视为 stale，和 NestJS 一致）
			var activeStates []*proxycore.ProxyRuntimeState
			var staleFields []string
			for field, jsonVal := range shardMap {
				state, err := proxycore.DeserializeRuntimeState(proxyID, contextKey, jsonVal)
				if err != nil {
					runtimeLog.Errorf("[ProxyRuntime] 反序列化代理统计分片失败 key=%s field=%s err=%v", key, field, err)
					staleFields = append(staleFields, field)
					continue
				}
				if state.LastActive > 0 && now-state.LastActive <= 120_000 {
					activeStates = append(activeStates, state)
				} else {
					staleFields = append(staleFields, field)
				}
			}
			// 清理 stale 分片
			if len(staleFields) > 0 {
				if err := s.redis.HDel(s.ctx, key, staleFields...).Err(); err != nil {
					return err
				}
			}
			if len(activeStates) == 0 {
				continue
			}
			// 取最近活跃的分片作为基础
			newest := activeStates[0]
			for _, st := range activeStates[1:] {
				if st.LastActive > newest.LastActive {
					newest = st
				}
			}
			// 聚合多分片
			if len(activeStates) > 1 {
				if configVal, ok := s.proxyConfigs.Load(proxyID); ok {
					config := configVal.(*proxycore.ProxyStaticConfig)
					s.mergeShardStates(newest, activeStates, config)
				} else {
					// 无配置时仍聚合熔断器和慢启动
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
				}
			}
			if err := s.redis.Eval(s.ctx, rediskey.WriteStatsLua, []string{key, rediskey.ProxyStatsKeys(proxyID)}, "", "", int64(rediskey.TTLProxyStats/time.Second)).Err(); err != nil {
				return err
			}
			stateKey := fmt.Sprintf("%d:%s", proxyID, contextKey)
			s.storeProxyState(stateKey, newest)
			restored++
		}
		cursor = nextCursor
		if cursor == 0 {
			break
		}
	}

	if restored > 0 {
		runtimeLog.Infof("[ProxyRuntime] 从 Redis 恢复 %d 个运行时状态", restored)
	}
	return nil
}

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

func (s *ProxyRuntimeService) groupInTenant(groupID int, tenantID *int) bool {
	value, ok := s.groupConfigs.Load(groupID)
	return ok && (tenantID == nil || !appconfig.C.App.TenantEnable || value.(*groupConfigEntry).TenantID == *tenantID)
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
type TLSProfileProvider interface {
	ResolveTLSProfile(tenantID, profileID int) *tlsfingerprint.Profile
	TLSVersion() int64
}

// cachedProxyClient 缓存的代理 client。configHash 管非指纹类配置（timeout/connections/keepAlive 等）变更失效；
// 指纹维度由 cacheKey 里的 effectiveProfileID + tlsVersion 负责。
type cachedProxyClient struct {
	client     *http.Client
	configHash string
	lastUsed   atomic.Int64 // unixnano，供空闲清理
}

// SetTLSProvider 注入 TLS 指纹解析能力（router 接线时传 HttpPoolService）
func (s *ProxyRuntimeService) SetTLSProvider(p TLSProfileProvider) { s.tlsProvider = p }

// BuildHTTPClientForProxy 构建代理 HTTP client（支持 HTTP/HTTPS/SOCKS5）
// 复用 proxy_health_service.buildHTTPClient 的逻辑，供 claude_auth 等模块使用
func (s *ProxyRuntimeService) BuildHTTPClientForProxy(proxyUrl string) *http.Client {
	return buildProxyHTTPClient(proxyUrl, 120*time.Second)
}

// BuildHTTPClientForProxyWithConfig 构建/复用带三级 transport config 的代理 HTTP client。
// channelTlsFpOverride: 渠道级 TLS 指纹覆写，优先于 proxy/group 级（对齐 NestJS getUndiciDispatcher）；0 表示不覆写。
// relayTimeout: client 级整体超时。转发热路径传 0（不设绝对超时，交给 per-request context，避免经代理长流被 120s 截断；对齐直连池 NewClient(0)）；
//
//	无 context 的冷路径（gpt token 刷新/账号管理/claude_auth OAuth）传 120s 保留超时兜底。
//
// 关键：按 proxyURL+proxyID+groupID+指纹(ID+内容版本)+timeout 缓存复用，避免每请求新建 transport 导致代理连接零复用。
func (s *ProxyRuntimeService) BuildHTTPClientForProxyWithConfig(tenantID int, proxyUrl string, proxyID, groupID, channelTlsFpOverride int, relayTimeout time.Duration) (*http.Client, error) {
	tc, err := s.ResolveTransportConfig(tenantID, proxyID, groupID)
	if err != nil {
		return nil, err
	}
	// 渠道级覆写优先于 proxy/group 级（对齐 NestJS: channelTlsFpOverride 覆盖 config.tlsFingerprintProfileId）
	effectiveProfileID := channelTlsFpOverride
	if effectiveProfileID == 0 && tc.TlsFingerprintProfileId != nil {
		effectiveProfileID = *tc.TlsFingerprintProfileId
	}
	var profile *tlsfingerprint.Profile
	var tlsVer int64
	if effectiveProfileID != 0 && s.tlsProvider != nil {
		profile = s.tlsProvider.ResolveTLSProfile(tenantID, effectiveProfileID)
		tlsVer = s.tlsProvider.TLSVersion()
	}
	// cacheKey 纳入 effectiveProfileID + tlsVer：同 ID 指纹内容被改 → 版本 +1 → key 变 → 强制重建
	// （对齐直连池 http_pool_service.go AcquireRelayClient 的 ":fp:v" 维度，覆盖"同 ID profile 内容变更"边界）
	// 再纳入 relayTimeout：同代理被热路径(0)与冷路径(120s)共用时各缓存一份，避免 client.Timeout 串味
	cacheKey := fmt.Sprintf("tenant%d|%s|%d|%d|fp%d|v%d|t%d", tenantID, proxyUrl, proxyID, groupID, effectiveProfileID, tlsVer, int64(relayTimeout))
	configHash := hashTransportConfig(&tc)
	if v, ok := s.proxyClientCache.Load(cacheKey); ok {
		entry := v.(*cachedProxyClient)
		if entry.configHash == configHash {
			entry.lastUsed.Store(time.Now().UnixNano())
			return entry.client, nil
		}
		entry.client.CloseIdleConnections() // 非指纹类配置变更：关旧空闲连接后重建（in-flight 不受影响）
	}
	client := buildProxyHTTPClientFull(proxyUrl, relayTimeout, &tc, profile)
	entry := &cachedProxyClient{client: client, configHash: configHash}
	entry.lastUsed.Store(time.Now().UnixNano())
	s.proxyClientCache.Store(cacheKey, entry)
	return client, nil
}

// BuildHTTPClientForProxyWithTLS 构建带 utls 指纹的代理 HTTP client（无缓存，当前无转发热路径调用方）
func (s *ProxyRuntimeService) BuildHTTPClientForProxyWithTLS(tenantID int, proxyUrl string, proxyID, groupID int, tlsProfile *tlsfingerprint.Profile) (*http.Client, error) {
	tc, err := s.ResolveTransportConfig(tenantID, proxyID, groupID)
	if err != nil {
		return nil, err
	}
	return buildProxyHTTPClientFull(proxyUrl, 120*time.Second, &tc, tlsProfile), nil
}

// hashTransportConfig 对传输层配置做稳定 hash（字段均为基本类型指针，JSON 串足够稳定）
func hashTransportConfig(tc *proxycore.TransportConfig) string {
	b, _ := json.Marshal(tc)
	return string(b)
}

// proxyClientCleanupLoop 周期回收长时间空闲的代理 client（指纹版本递增会留下旧 cacheKey，靠它清理，避免无界增长）
func (s *ProxyRuntimeService) proxyClientCleanupLoop() {
	ticker := time.NewTicker(5 * time.Minute)
	defer ticker.Stop()
	for {
		select {
		case <-s.ctx.Done():
			return
		case <-ticker.C:
			cutoff := time.Now().Add(-10 * time.Minute).UnixNano()
			s.proxyClientCache.Range(func(k, v interface{}) bool {
				entry := v.(*cachedProxyClient)
				if entry.lastUsed.Load() < cutoff {
					entry.client.CloseIdleConnections()
					s.proxyClientCache.Delete(k)
				}
				return true
			})
		}
	}
}
