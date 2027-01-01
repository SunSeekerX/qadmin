package proxyservice

import (
	"context"
	"encoding/json"
	"fmt"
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
	s.rebuildAllRouteTables()
	go s.subscribePubSub()
	go s.proxyClientCleanupLoop()
	runtimeLog.Info("[ProxyRuntime] 初始化完成")
}

// Stop 停止 Pub/Sub 订阅
func (s *ProxyRuntimeService) Stop() {
	s.cancel()
}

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

