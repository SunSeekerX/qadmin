package handler

import (
	"context"
	"encoding/json"
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/dto"
	baseRedisKey "server_go/internal/base/rediskey"
	svc "server_go/internal/base/service"
	rds "server_go/pkg/redis"
	"server_go/pkg/response"
)

// MonitorHandler 系统监控 Handler
type MonitorHandler struct {
	MonitorSvc    *svc.MonitorService
	DatabaseSvc   *svc.DatabaseService
	OnlineSvc     *svc.OnlineService
	dashboardFeed *dashboardFeed
}

func NewMonitorHandler(monSvc *svc.MonitorService, dbSvc *svc.DatabaseService, onlineSvc *svc.OnlineService) *MonitorHandler {
	h := &MonitorHandler{
		MonitorSvc:  monSvc,
		DatabaseSvc: dbSvc,
		OnlineSvc:   onlineSvc,
	}
	h.dashboardFeed = newDashboardFeed(h.dashboardSnapshot)
	return h
}

// ========== Dashboard / Server ==========

// Dashboard GET /monitor/dashboard — 仪表盘聚合数据
func (h *MonitorHandler) Dashboard(c *gin.Context) {
	response.Ok(c, h.dashboardSnapshot(c.Request.Context()))
}

func (h *MonitorHandler) dashboardSnapshot(_ context.Context) map[string]interface{} {
	data := h.MonitorSvc.GetDashboard()
	cluster := h.MonitorSvc.GetAllWorkerMetrics()
	return map[string]interface{}{
		"server":     data.Server,
		"mysql":      data.Mysql,
		"redis":      data.Redis,
		"clickhouse": data.Clickhouse,
		"process":    data.Process,
		"cluster":    cluster,
	}
}

// ========== Cache ==========

func (h *MonitorHandler) Server(c *gin.Context) { response.Ok(c, h.MonitorSvc.GetServerInfo()) }

func (h *MonitorHandler) SchemaDiff(c *gin.Context) {
	v, err := h.DatabaseSvc.GetSchemaDiff(c.Request.Context())
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, v)
}

func (h *MonitorHandler) CacheOverview(c *gin.Context) {
	response.Ok(c, h.MonitorSvc.GetRedisInfoPayload())
}

func (h *MonitorHandler) CacheNames(c *gin.Context) {
	// 对齐 NestJS cacheList：cacheName 为完整 key 前缀，getKeys 按 `cacheName:*` 扫描
	names := []map[string]interface{}{
		{"cacheName": baseRedisKey.CaptchaPrefix[:len(baseRedisKey.CaptchaPrefix)-1], "remark": "验证码"},
		{"cacheName": baseRedisKey.AdminPrefix + "token", "remark": "用户Token"},
		{"cacheName": baseRedisKey.AdminPrefix + "tokens", "remark": "用户多会话Token"},
		{"cacheName": baseRedisKey.AdminPrefix + "version", "remark": "Token版本号"},
		{"cacheName": baseRedisKey.AdminPrefix + "name", "remark": "用户名缓存"},
		{"cacheName": baseRedisKey.AdminPrefix + "nick_name", "remark": "昵称缓存"},
		{"cacheName": baseRedisKey.AdminPrefix + "dept_id", "remark": "部门ID缓存"},
		{"cacheName": baseRedisKey.AdminPrefix + "dept_name", "remark": "部门名缓存"},
		{"cacheName": baseRedisKey.AdminPrefix + "permissions", "remark": "用户权限"},
		{"cacheName": baseRedisKey.AdminPrefix + "role_keys", "remark": "角色标识"},
		{"cacheName": baseRedisKey.AdminPrefix + "roles", "remark": "用户角色"},
		{"cacheName": baseRedisKey.AdminPrefix + "online", "remark": "在线用户"},
		{"cacheName": baseRedisKey.AdminPrefix + "login_attempts", "remark": "登录失败计数"},
		{"cacheName": strings.TrimSuffix(baseRedisKey.SysConfigPattern, ":*"), "remark": "系统配置缓存"},
		{"cacheName": strings.TrimSuffix(baseRedisKey.SysDictPattern, ":*"), "remark": "系统字典缓存"},
	}
	response.Ok(c, names)
}

func (h *MonitorHandler) CacheKeys(c *gin.Context) {
	cacheName := c.Param("cacheName")
	patterns := monitorCachePatterns(cacheName)
	if len(patterns) == 0 {
		response.Ok(c, []interface{}{})
		return
	}
	ctx := context.Background()
	keySet := make(map[string]struct{})
	for _, pattern := range patterns {
		var cursor uint64
		for {
			keys, next, err := rds.Client.Scan(ctx, cursor, pattern, 200).Result()
			if err != nil {
				break
			}
			for _, key := range keys {
				keySet[key] = struct{}{}
			}
			cursor = next
			if cursor == 0 {
				break
			}
		}
	}
	keys := make([]string, 0, len(keySet))
	for key := range keySet {
		keys = append(keys, key)
	}
	response.Ok(c, keys)
}

func (h *MonitorHandler) CacheValue(c *gin.Context) {
	cacheName := c.Param("cacheName")
	cacheKey := strings.TrimPrefix(c.Param("cacheKey"), "/")
	if cacheName == "" || cacheKey == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	// 安全边界：cacheKey 必须落在该 cacheName 类别覆盖的前缀下，防越权读任意 Redis key
	if !keyMatchesCacheName(cacheName, cacheKey) {
		response.Fail(c, "非法缓存键")
		return
	}
	ctx := context.Background()
	valueType, err := rds.Client.Type(ctx, cacheKey).Result()
	if err != nil {
		response.Fail(c, "读取缓存失败")
		return
	}
	if valueType == "none" {
		response.Fail(c, "缓存不存在")
		return
	}
	cacheValue := ""
	switch valueType {
	case "string":
		cacheValue, err = rds.Client.Get(ctx, cacheKey).Result()
		if err != nil {
			response.Fail(c, "读取缓存失败")
			return
		}
	case "hash":
		hashValue, err := rds.Client.HGetAll(ctx, cacheKey).Result()
		if err != nil {
			response.Fail(c, "读取缓存失败")
			return
		}
		raw, err := json.MarshalIndent(hashValue, "", "  ")
		if err != nil {
			response.Fail(c, "读取缓存失败")
			return
		}
		cacheValue = string(raw)
	case "list":
		listValue, err := rds.Client.LRange(ctx, cacheKey, 0, 99).Result()
		if err != nil {
			response.Fail(c, "读取缓存失败")
			return
		}
		raw, err := json.MarshalIndent(listValue, "", "  ")
		if err != nil {
			response.Fail(c, "读取缓存失败")
			return
		}
		cacheValue = string(raw)
	case "set":
		setValue, err := rds.Client.SMembers(ctx, cacheKey).Result()
		if err != nil {
			response.Fail(c, "读取缓存失败")
			return
		}
		raw, err := json.MarshalIndent(setValue, "", "  ")
		if err != nil {
			response.Fail(c, "读取缓存失败")
			return
		}
		cacheValue = string(raw)
	case "zset":
		zsetValue, err := rds.Client.ZRangeWithScores(ctx, cacheKey, 0, 99).Result()
		if err != nil {
			response.Fail(c, "读取缓存失败")
			return
		}
		raw, err := json.MarshalIndent(zsetValue, "", "  ")
		if err != nil {
			response.Fail(c, "读取缓存失败")
			return
		}
		cacheValue = string(raw)
	default:
		cacheValue = valueType
	}
	response.Ok(c, map[string]interface{}{
		"cacheName":  cacheName,
		"cacheKey":   cacheKey,
		"cacheValue": cacheValue,
	})
}

func (h *MonitorHandler) ClearCacheName(c *gin.Context) {
	cacheName := c.Param("cacheName")
	patterns := monitorCachePatterns(cacheName)
	if len(patterns) == 0 {
		response.OkMsg(c, "ok")
		return
	}
	ctx := context.Background()
	for _, pattern := range patterns {
		var cursor uint64
		for {
			keys, next, err := rds.Client.Scan(ctx, cursor, pattern, 200).Result()
			if err != nil {
				response.Fail(c, "清理缓存失败")
				return
			}
			if len(keys) > 0 {
				if err := rds.Client.Del(ctx, keys...).Err(); err != nil {
					response.Fail(c, "清理缓存失败")
					return
				}
			}
			cursor = next
			if cursor == 0 {
				break
			}
		}
	}
	response.OkMsg(c, "ok")
}

func (h *MonitorHandler) ClearCacheKey(c *gin.Context) {
	cacheKey := strings.TrimPrefix(c.Param("cacheKey"), "/")
	if cacheKey != "" {
		// 安全边界：只允许清理可监控前缀下的 key，防越权删 workers/lock 等运行态协同 key
		if !isMonitorableCacheKey(cacheKey) {
			response.Fail(c, "非法缓存键")
			return
		}
		if err := rds.Client.Del(context.Background(), cacheKey).Err(); err != nil {
			response.Fail(c, "清理缓存失败")
			return
		}
	}
	response.OkMsg(c, "ok")
}

func (h *MonitorHandler) ClearCacheAll(c *gin.Context) {
	ctx := context.Background()
	// 只清登录态/配置缓存前缀，不动 workers/lock 等运行态协同 key（对齐 NestJS clearCacheAll 仅清白名单类别）
	patterns := []string{baseRedisKey.AdminPrefix + "*", baseRedisKey.CaptchaPrefix + "*", baseRedisKey.SysPrefix + "*"}
	for _, pattern := range patterns {
		var cursor uint64
		for {
			keys, next, err := rds.Client.Scan(ctx, cursor, pattern, 500).Result()
			if err != nil {
				response.Fail(c, "清理缓存失败")
				return
			}
			if len(keys) > 0 {
				if err := rds.Client.Del(ctx, keys...).Err(); err != nil {
					response.Fail(c, "清理缓存失败")
					return
				}
			}
			cursor = next
			if cursor == 0 {
				break
			}
		}
	}
	response.OkMsg(c, "ok")
}

func monitorCachePatterns(cacheName string) []string {
	// 对齐 NestJS：cacheName 为完整 key 前缀（如 "qadmin:sys:dict"），SCAN 模式 = cacheName:*
	// 白名单校验：只允许 qadmin: 下的应用缓存前缀，排除 workers/lock 等运行态协同 key
	allowed := []string{
		baseRedisKey.CaptchaPrefix[:len(baseRedisKey.CaptchaPrefix)-1],
		baseRedisKey.AdminPrefix + "token",
		baseRedisKey.AdminPrefix + "tokens",
		baseRedisKey.AdminPrefix + "version",
		baseRedisKey.AdminPrefix + "name",
		baseRedisKey.AdminPrefix + "nick_name",
		baseRedisKey.AdminPrefix + "dept_id",
		baseRedisKey.AdminPrefix + "dept_name",
		baseRedisKey.AdminPrefix + "permissions",
		baseRedisKey.AdminPrefix + "role_keys",
		baseRedisKey.AdminPrefix + "roles",
		baseRedisKey.AdminPrefix + "online",
		baseRedisKey.AdminPrefix + "login_attempts",
		strings.TrimSuffix(baseRedisKey.SysConfigPattern, ":*"),
		strings.TrimSuffix(baseRedisKey.SysDictPattern, ":*"),
	}
	for _, a := range allowed {
		if a == cacheName {
			return []string{cacheName + ":*"}
		}
	}
	return nil
}

// keyMatchesCacheName 校验 cacheKey 落在该类别覆盖的前缀下，防越权读/删任意 Redis key
func keyMatchesCacheName(cacheName, cacheKey string) bool {
	return strings.HasPrefix(cacheKey, cacheName+":")
}

// isMonitorableCacheKey 校验 cacheKey 落在任一可监控前缀下（用于无 cacheName 的清理路径）
func isMonitorableCacheKey(cacheKey string) bool {
	for _, prefix := range []string{baseRedisKey.AdminPrefix, baseRedisKey.CaptchaPrefix, baseRedisKey.SysPrefix} {
		if strings.HasPrefix(cacheKey, prefix) {
			return true
		}
	}
	return false
}

// ========== Database ==========

// ListTables GET /monitor/database/tables
func (h *MonitorHandler) ListTables(c *gin.Context) {
	tables, err := h.DatabaseSvc.ListTables()
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, tables)
}

// GetColumns GET /monitor/database/columns/:tableName
func (h *MonitorHandler) GetColumns(c *gin.Context) {
	tableName := c.Param("tableName")
	columns, err := h.DatabaseSvc.GetColumns(tableName)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, columns)
}

// GetIndexes GET /monitor/database/indexes/:tableName
func (h *MonitorHandler) GetIndexes(c *gin.Context) {
	tableName := c.Param("tableName")
	indexes, err := h.DatabaseSvc.GetIndexes(tableName)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, indexes)
}

// GetTableData GET /monitor/database/data/:tableName
func (h *MonitorHandler) GetTableData(c *gin.Context) {
	tableName := c.Param("tableName")
	pageNum, pageSize := svc.ParsePageParams(c.DefaultQuery("pageNum", "1"), c.DefaultQuery("pageSize", "100"))
	data, err := h.DatabaseSvc.GetTableDataFiltered(tableName, dto.TableDataQuery{
		PageNum:       pageNum,
		PageSize:      pageSize,
		FilterColumn:  c.Query("filterColumn"),
		FilterValue:   c.Query("filterValue"),
		FilterMode:    c.DefaultQuery("filterMode", "like"),
		OrderByColumn: c.Query("orderByColumn"),
		IsAsc:         c.Query("isAsc"),
	})
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, data)
}

// GetCreateSQL GET /monitor/database/create-sql/:tableName
func (h *MonitorHandler) GetCreateSQL(c *gin.Context) {
	tableName := c.Param("tableName")
	result, err := h.DatabaseSvc.GetCreateSQL(tableName)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, result)
}

// ========== Online ==========

// ListOnline GET /monitor/online/list
func (h *MonitorHandler) ListOnline(c *gin.Context) {
	ipaddr := c.Query("ipaddr")
	userName := c.Query("userName")
	data, err := h.OnlineSvc.ListOnline(ipaddr, userName)
	if err != nil {
		response.Fail(c, "查询在线用户失败: "+err.Error())
		return
	}
	response.Ok(c, data)
}

// ForceLogout DELETE /monitor/online/:tokenKey
func (h *MonitorHandler) ForceLogout(c *gin.Context) {
	tokenKey := c.Param("tokenKey")
	if tokenKey == "" {
		tokenKey = c.Param("tokenId")
	}
	if err := h.OnlineSvc.ForceLogout(tokenKey); err != nil {
		response.Fail(c, "强退失败: "+err.Error())
		return
	}
	response.Ok(c)
}

// ========== Resource ==========

// GetTableSizes GET /monitor/resource/table-sizes
func (h *MonitorHandler) GetTableSizes(c *gin.Context) {
	response.Ok(c, h.MonitorSvc.GetLatestTableSizes())
}

// GetTableSizeTrend GET /monitor/resource/table-sizes/trend
func (h *MonitorHandler) GetTableSizeTrend(c *gin.Context) {
	days, _ := strconv.Atoi(c.DefaultQuery("days", "7"))
	if days < 1 {
		response.ValidationFailed(c, "days 必须大于 0")
		return
	}
	response.Ok(c, h.MonitorSvc.GetTableSizeTrend(c.Query("tableName"), days))
}

// GetRedisMemory GET /monitor/resource/redis-memory
func (h *MonitorHandler) GetRedisMemory(c *gin.Context) {
	response.Ok(c, h.MonitorSvc.GetLatestRedisMemory())
}

// GetRedisMemoryHistory GET /monitor/resource/redis-memory/history
func (h *MonitorHandler) GetRedisMemoryHistory(c *gin.Context) {
	limit, _ := strconv.ParseInt(c.DefaultQuery("limit", "24"), 10, 64)
	response.Ok(c, h.MonitorSvc.GetRedisMemoryHistory(limit))
}

// ========== Worker ==========

// GetWorkerList GET /monitor/worker/list
func (h *MonitorHandler) GetWorkerList(c *gin.Context) {
	response.Ok(c, h.MonitorSvc.GetWorkerList())
}

// GetWorkerMetrics GET /monitor/worker/metrics
func (h *MonitorHandler) GetWorkerMetrics(c *gin.Context) {
	response.Ok(c, h.MonitorSvc.GetAllWorkerMetrics())
}

// GetWorkerTrends GET /monitor/worker/trends
func (h *MonitorHandler) GetWorkerTrends(c *gin.Context) {
	workerID := c.Query("workerId")
	if workerID == "" {
		response.Ok(c, h.MonitorSvc.GetLocalTrends())
		return
	}
	if workerID == h.MonitorSvc.GetWorkerID() {
		response.Ok(c, h.MonitorSvc.GetLocalTrends())
		return
	}
	if workerID == "all" {
		response.Ok(c, h.MonitorSvc.GetWorkerTrends(workerID))
		return
	}
	allWorkerTrends := h.MonitorSvc.GetWorkerTrends(workerID)
	response.Ok(c, allWorkerTrends[workerID])
}
