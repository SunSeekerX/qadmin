package proxyhandler

import (
	"context"
	"crypto/tls"
	"encoding/json"
	"errors"
	"fmt"
	"net"
	"strconv"
	"strings"
	"time"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/internal/base/middleware"
	"server_go/internal/base/tenant"
	proxymodel "server_go/internal/biz/proxy_pool/model"
	proxyrediskey "server_go/internal/biz/proxy_pool/rediskey"
	svc "server_go/internal/biz/proxy_pool/service"
	"server_go/pkg/i18n"
	rds "server_go/pkg/redis"
	"server_go/pkg/response"
	"server_go/pkg/types"
)

// ProxyHandler 代理池管理 Handler
type ProxyHandler struct {
	PoolSvc       *svc.ProxyPoolService
	HealthSvc     *svc.ProxyHealthService
	RuntimeSvc    *svc.ProxyRuntimeService
	StressSvc     *svc.ProxyStressService
	StressTaskMgr *svc.StressTaskManager
	StatsCH       *svc.ProxyStatsChService
}

func NewProxyHandler(poolSvc *svc.ProxyPoolService, healthSvc *svc.ProxyHealthService, runtimeSvc *svc.ProxyRuntimeService, stressSvc *svc.ProxyStressService) *ProxyHandler {
	return &ProxyHandler{
		PoolSvc:       poolSvc,
		HealthSvc:     healthSvc,
		RuntimeSvc:    runtimeSvc,
		StressSvc:     stressSvc,
		StressTaskMgr: svc.NewStressTaskManager(stressSvc),
	}
}

func (h *ProxyHandler) pool(c *gin.Context) *svc.ProxyPoolService {
	return h.PoolSvc.ForTenant(tenant.TenantFilter(c))
}

func proxyFailure(c *gin.Context, err error, message string) {
	if errors.Is(err, gorm.ErrRecordNotFound) {
		response.FailBiz(c, middleware.GetLang(c), i18n.Biz("NOT_FOUND", nil))
		return
	}
	response.Fail(c, message)
}

// RegisterPublicRoutes 注册无需认证的路由（SSE 流）
func (h *ProxyHandler) RegisterPublicRoutes(api *gin.RouterGroup) {
	api.GET("/proxy/stress-test/stream/:taskId", h.StressTestStream)
}

// RegisterRoutes 注册路由到 auth group
// 对齐 qadmin nav 权限网关约定：读接口仅需 JWT（无权限），写接口按 biz:proxy:add/edit/remove 校验权限
func (h *ProxyHandler) RegisterRoutes(auth *gin.RouterGroup) {
	// 权限声明辅助函数（与 system 模块 routes.go 同款）
	perm := func(s string) gin.HandlerFunc {
		return middleware.RequiresPermissions([]string{s}, "OR")
	}
	p := auth.Group("/proxy")
	{
		// ========== 读接口：仅需 JWT，无权限 ==========
		p.GET("/init", h.Init)
		p.GET("/list", h.List)
		p.GET("/stress-test/targets", h.StressTestTargets)
		p.GET("/stress-test/tasks", h.StressTestTasks)
		p.GET("/group/list", h.ListGroups)
		// POST /groups/batch 为批量 getter，无权限
		p.POST("/groups/batch", h.BatchGetProxyGroups)
		p.GET("/config/health-check", h.GetHealthCheckConfig)
		p.GET("/config/transport", h.GetTransportConfig)
		p.GET("/route-stats", h.GetRouteStats)
		p.GET("/stats/dashboard", h.StatsDashboard)
		p.GET("/stats/switch-logs", h.StatsSwitchLogs)
		p.GET("/tls-profiles/list", h.ListTlsProfiles)
		p.GET("/tls-profiles/:id", h.GetTlsProfile)

		// ========== biz:proxy:add ==========
		p.POST("/batch", perm("biz:proxy:add"), h.BatchCreate)
		p.POST("/group", perm("biz:proxy:add"), h.CreateGroup)
		p.POST("/tls-profiles", perm("biz:proxy:add"), h.CreateTlsProfile)

		// ========== biz:proxy:edit ==========
		p.POST("/health-check/all", perm("biz:proxy:edit"), h.CheckAllProxies)
		p.POST("/batch-check", perm("biz:proxy:edit"), h.BatchCheckURLs)
		p.POST("/stress-test", perm("biz:proxy:edit"), h.StressTestStart)
		p.POST("/stress-test/stop/:taskId", perm("biz:proxy:edit"), h.StressTestStop)
		p.PUT("/group/:id", perm("biz:proxy:edit"), h.UpdateGroup)
		p.PUT("/config/health-check", perm("biz:proxy:edit"), h.UpdateHealthCheckConfig)
		p.PUT("/config/transport", perm("biz:proxy:edit"), h.UpdateTransportConfig)
		p.PUT("/tls-profiles/:id", perm("biz:proxy:edit"), h.UpdateTlsProfile)
		p.POST("/tls-profiles/test", perm("biz:proxy:edit"), h.TestTlsProfile)

		// ========== biz:proxy:remove ==========
		// 批量删除（放在 :id 前面，避免路由冲突）
		p.DELETE("/batch/:ids", perm("biz:proxy:remove"), h.BatchDelete)
		p.DELETE("/group/:id", perm("biz:proxy:remove"), h.DeleteGroup)
		p.DELETE("/tls-profiles/:id", perm("biz:proxy:remove"), h.DeleteTlsProfile)

		// ========== 单个代理 CRUD（:id 通配路由放后面）==========
		p.GET("/:id", h.GetByID)
		p.POST("", perm("biz:proxy:add"), h.Create)
		p.PUT("/:id", perm("biz:proxy:edit"), h.Update)
		p.DELETE("/:id", perm("biz:proxy:remove"), h.Delete)

		// 单代理操作（biz:proxy:edit）
		p.POST("/:id/health-check", perm("biz:proxy:edit"), h.CheckProxy)
		p.POST("/:id/quality-check", perm("biz:proxy:edit"), h.QualityCheck)
		p.PUT("/:id/groups", perm("biz:proxy:edit"), h.SetProxyGroups)

		// 健康检查历史
		p.GET("/:id/health-history", h.GetHealthHistory)
		p.DELETE("/:id/health-history", perm("biz:proxy:remove"), h.ClearHealthHistory)

		// 代理分组关联（读）
		p.GET("/:id/groups", h.GetProxyGroups)

		// per-context 运行态统计（读）
		p.GET("/:id/context-stats", h.GetContextStats)

		// 单代理 ClickHouse 历史（读）
		p.GET("/:id/latency-trend", h.LatencyTrend)
		p.GET("/:id/context-history", h.ContextHistory)
	}
}

// ========== 初始化 ==========

// Init GET /proxy/init
func (h *ProxyHandler) Init(c *gin.Context) {
	data, err := h.pool(c).GetInitData(h.HealthSvc)
	if err != nil {
		response.Fail(c, "获取初始化数据失败")
		return
	}
	response.Ok(c, data)
}

// ========== 代理 CRUD ==========

// List GET /proxy/list
func (h *ProxyHandler) List(c *gin.Context) {
	var req svc.QueryProxyReq
	if err := c.ShouldBindQuery(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	list, total, err := h.pool(c).List(req)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, map[string]interface{}{"rows": list, "total": total})
}

// GetByID GET /proxy/:id
func (h *ProxyHandler) GetByID(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	p, err := h.pool(c).GetByID(id)
	if err != nil {
		proxyFailure(c, err, "查询失败")
		return
	}
	response.Ok(c, p)
}

// Create POST /proxy
func (h *ProxyHandler) Create(c *gin.Context) {
	var req CreateProxyReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	p := &proxymodel.ProxyPool{Name: req.Name, URL: req.URL}
	p.Remark = req.Remark
	if req.BaseWeight != nil {
		p.BaseWeight = *req.BaseWeight
	}
	if req.Tier != nil {
		p.Tier = *req.Tier
	}
	if req.SoftConcurrencyLimit != nil {
		p.SoftConcurrencyLimit = *req.SoftConcurrencyLimit
	}
	if req.HardConcurrencyLimit != nil {
		p.HardConcurrencyLimit = *req.HardConcurrencyLimit
	}
	if sanitized := svc.SanitizeTransportConfig(req.TransportConfig); sanitized != nil {
		p.TransportConfig = sanitized
	}
	if err := h.pool(c).Create(p); err != nil {
		proxyFailure(c, err, "创建失败")
		return
	}
	response.Created(c, map[string]interface{}{"id": p.ID, "message": "创建成功"})
}

// BatchCreate POST /proxy/batch
func (h *ProxyHandler) BatchCreate(c *gin.Context) {
	var req BatchCreateReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}

	var items []proxymodel.ProxyPool
	for _, item := range req.Items {
		items = append(items, proxymodel.ProxyPool{Name: item.Name, URL: item.URL})
	}

	created, failed, createdIDs, errors := h.pool(c).BatchCreate(items)
	msg := svc.FormatMessage("已创建 %d 个代理", created)
	if failed > 0 {
		msg = svc.FormatMessage("已创建 %d 个，失败 %d 个", created, failed)
	}
	response.Created(c, map[string]interface{}{
		"message":    msg,
		"created":    created,
		"failed":     failed,
		"createdIds": createdIDs,
		"errors":     errors,
	})
}

// Update PUT /proxy/:id
func (h *ProxyHandler) Update(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	var req map[string]interface{}
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	// 映射 camelCase 到 snake_case
	updates := camelToSnakeMap(req)
	if raw, ok := updates["transport_config"].(types.JSONMap); ok {
		updates["transport_config"] = svc.SanitizeTransportConfig(raw)
	}
	if err := h.pool(c).Update(id, updates); err != nil {
		proxyFailure(c, err, "更新失败")
		return
	}
	response.Ok(c, map[string]interface{}{"message": "更新成功"})
}

// Delete DELETE /proxy/:id
func (h *ProxyHandler) Delete(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.pool(c).Delete(id); err != nil {
		proxyFailure(c, err, "删除失败")
		return
	}
	response.Ok(c, map[string]interface{}{"message": "删除成功"})
}

// BatchDelete DELETE /proxy/batch/:ids
func (h *ProxyHandler) BatchDelete(c *gin.Context) {
	idsStr := c.Param("ids")
	parts := strings.Split(idsStr, ",")
	var ids []int
	for _, s := range parts {
		id, err := strconv.Atoi(strings.TrimSpace(s))
		if err != nil {
			continue
		}
		ids = append(ids, id)
	}
	if len(ids) == 0 {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.pool(c).BatchDelete(ids); err != nil {
		proxyFailure(c, err, "批量删除失败")
		return
	}
	response.Ok(c, map[string]interface{}{"message": svc.FormatMessage("已删除 %d 个代理", len(ids))})
}

// ========== 健康检查 ==========

// CheckProxy POST /proxy/:id/health-check
func (h *ProxyHandler) CheckProxy(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	result, err := h.HealthSvc.ForTenant(tenant.TenantFilter(c)).CheckProxyByID(id)
	if err != nil {
		proxyFailure(c, err, "健康检查失败")
		return
	}
	response.Ok(c, result)
}

// CheckAllProxies POST /proxy/health-check/all
func (h *ProxyHandler) CheckAllProxies(c *gin.Context) {
	started, err := h.HealthSvc.ForTenant(tenant.TenantFilter(c)).TryManualCheckAll()
	if err != nil {
		response.Fail(c, "健康检查失败")
		return
	}
	msg := "健康检查完成"
	if !started {
		msg = "已有健康检查在进行中，请稍后重试"
	}
	response.Ok(c, map[string]interface{}{"started": started, "message": msg})
}

// BatchCheckURLs POST /proxy/batch-check
func (h *ProxyHandler) BatchCheckURLs(c *gin.Context) {
	var req BatchCheckURLsReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if len(req.URLs) == 0 {
		response.Ok(c, map[string]interface{}{"results": []interface{}{}, "truncated": false, "total": 0, "checked": 0})
		return
	}

	// 限制单次最多 100 个
	truncated := len(req.URLs) > 100
	urls := req.URLs
	if truncated {
		urls = req.URLs[:100]
	}

	results := h.HealthSvc.ForTenant(tenant.TenantFilter(c)).BatchCheckURLs(urls)
	response.Ok(c, map[string]interface{}{
		"results":   results,
		"truncated": truncated,
		"total":     len(req.URLs),
		"checked":   len(urls),
	})
}

// QualityCheck POST /proxy/:id/quality-check
func (h *ProxyHandler) QualityCheck(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	result, err := h.HealthSvc.ForTenant(tenant.TenantFilter(c)).QualityCheck(id)
	if err != nil {
		proxyFailure(c, err, "质量检查失败")
		return
	}
	response.Ok(c, result)
}

// GetHealthHistory GET /proxy/:id/health-history
func (h *ProxyHandler) GetHealthHistory(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	entries, err := h.HealthSvc.ForTenant(tenant.TenantFilter(c)).GetHealthHistory(id)
	if err != nil {
		proxyFailure(c, err, "获取历史失败")
		return
	}
	response.Ok(c, entries)
}

// ClearHealthHistory DELETE /proxy/:id/health-history
func (h *ProxyHandler) ClearHealthHistory(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.HealthSvc.ForTenant(tenant.TenantFilter(c)).ClearHealthHistory(id); err != nil {
		proxyFailure(c, err, "清除失败")
		return
	}
	response.Ok(c, map[string]interface{}{"message": "已清除"})
}

// ========== 分组管理 ==========

// ListGroups GET /proxy/group/list
func (h *ProxyHandler) ListGroups(c *gin.Context) {
	list, err := h.pool(c).ListGroups()
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, map[string]interface{}{"rows": list})
}

// CreateGroup POST /proxy/group
func (h *ProxyHandler) CreateGroup(c *gin.Context) {
	var req CreateGroupReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	g := &proxymodel.ProxyGroup{Name: req.Name, Description: req.Description}
	if req.Status != nil {
		g.Status = *req.Status
	}
	if req.Sort != nil {
		g.Sort = *req.Sort
	}
	if sanitized := svc.SanitizeTransportConfig(req.TransportConfig); sanitized != nil {
		g.TransportConfig = sanitized
	}
	if err := h.pool(c).CreateGroup(g); err != nil {
		proxyFailure(c, err, "创建失败")
		return
	}
	response.Created(c, map[string]interface{}{"id": g.ID, "message": "创建成功"})
}

// UpdateGroup PUT /proxy/group/:id
func (h *ProxyHandler) UpdateGroup(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	var req map[string]interface{}
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	updates := camelToSnakeMap(req)
	if raw, ok := updates["transport_config"].(types.JSONMap); ok {
		updates["transport_config"] = svc.SanitizeTransportConfig(raw)
	}
	if err := h.pool(c).UpdateGroup(id, updates); err != nil {
		proxyFailure(c, err, "更新失败")
		return
	}
	response.Ok(c, map[string]interface{}{"message": "更新成功"})
}

// DeleteGroup DELETE /proxy/group/:id
func (h *ProxyHandler) DeleteGroup(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.pool(c).DeleteGroup(id); err != nil {
		proxyFailure(c, err, "删除失败")
		return
	}
	response.Ok(c, map[string]interface{}{"message": "删除成功"})
}

// ========== 代理-分组关联 ==========

// GetProxyGroups GET /proxy/:id/groups
func (h *ProxyHandler) GetProxyGroups(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	groupIDs, err := h.pool(c).GetProxyGroupIDs(id)
	if err != nil {
		proxyFailure(c, err, "查询失败")
		return
	}
	if groupIDs == nil {
		groupIDs = []int{}
	}
	response.Ok(c, groupIDs)
}

// SetProxyGroups PUT /proxy/:id/groups
func (h *ProxyHandler) SetProxyGroups(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	var req SetProxyGroupsReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.pool(c).SetProxyGroups(id, req.GroupIDs); err != nil {
		proxyFailure(c, err, "设置失败")
		return
	}
	response.Ok(c, map[string]interface{}{"message": "设置成功"})
}

// BatchGetProxyGroups POST /proxy/groups/batch
func (h *ProxyHandler) BatchGetProxyGroups(c *gin.Context) {
	var req BatchGetProxyGroupsReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	result, err := h.pool(c).BatchGetProxyGroups(req.ProxyIDs)
	if err != nil {
		proxyFailure(c, err, "查询失败")
		return
	}
	response.Ok(c, result)
}

// ========== 配置管理 ==========

// GetHealthCheckConfig GET /proxy/config/health-check
func (h *ProxyHandler) GetHealthCheckConfig(c *gin.Context) {
	cfg, err := h.pool(c).GetHealthCheckConfig()
	if err != nil {
		response.Fail(c, "获取配置失败")
		return
	}
	response.Ok(c, cfg)
}

// UpdateHealthCheckConfig PUT /proxy/config/health-check
func (h *ProxyHandler) UpdateHealthCheckConfig(c *gin.Context) {
	var req svc.HealthCheckConfigUpdate
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	cfg, err := h.pool(c).UpdateHealthCheckConfig(req)
	if err != nil {
		response.Fail(c, "更新配置失败")
		return
	}
	if h.HealthSvc != nil {
		if err := h.HealthSvc.ReloadConfig(); err != nil {
			response.Fail(c, "刷新健康检查配置失败")
			return
		}
	}
	if h.RuntimeSvc != nil {
		h.RuntimeSvc.PublishConfigChanged()
	}
	response.Ok(c, cfg)
}

// ========== 工具函数 ==========

// camelToSnakeMap 将 map 的 camelCase key 转为 snake_case
// 用于前端传 camelCase，数据库列是 snake_case 的场景
func camelToSnakeMap(m map[string]interface{}) map[string]interface{} {
	result := make(map[string]interface{}, len(m))
	for k, v := range m {
		result[camelToSnake(k)] = v
	}
	return result
}

func camelToSnake(s string) string {
	var buf strings.Builder
	for i, r := range s {
		if r >= 'A' && r <= 'Z' {
			if i > 0 {
				buf.WriteByte('_')
			}
			buf.WriteRune(r + 32) // toLower
		} else {
			buf.WriteRune(r)
		}
	}
	return buf.String()
}

// ========== 运行态统计 ==========

// GetRouteStats GET /proxy/route-stats
func (h *ProxyHandler) GetRouteStats(c *gin.Context) {
	if h.RuntimeSvc == nil {
		response.Fail(c, "运行态服务未初始化")
		return
	}
	response.Ok(c, h.RuntimeSvc.GetRouteStats(tenant.TenantFilter(c)))
}

// GetContextStats GET /proxy/:id/context-stats
func (h *ProxyHandler) GetContextStats(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if h.RuntimeSvc == nil {
		response.Fail(c, "运行态服务未初始化")
		return
	}
	response.Ok(c, map[string]interface{}{
		"workerId": h.RuntimeSvc.GetWorkerID(),
		"stats":    h.RuntimeSvc.GetProxyContextStats(id, tenant.TenantFilter(c)),
	})
}

// ========== ClickHouse 统计 ==========

// chUnavailable CH 不可用（未配置/未连接）时返回 503，对齐 NestJS 过滤器
func (h *ProxyHandler) chUnavailable(c *gin.Context) bool {
	if h.StatsCH == nil || !h.StatsCH.Enabled() {
		response.FailStatus(c, 503, 503, "ClickHouse 统计服务不可用")
		return true
	}
	return false
}

// StatsDashboard GET /proxy/stats/dashboard
func (h *ProxyHandler) StatsDashboard(c *gin.Context) {
	if h.chUnavailable(c) {
		return
	}
	timeRange := c.DefaultQuery("timeRange", "1h")
	defer func() {
		if r := recover(); r != nil {
			response.FailStatus(c, 503, 503, "ClickHouse 统计服务不可用")
		}
	}()
	data, err := h.StatsCH.ForTenant(tenant.TenantFilter(c)).QueryDashboard(timeRange)
	if err != nil {
		response.FailStatus(c, 503, 503, "ClickHouse 统计服务不可用")
		return
	}
	response.Ok(c, data)
}

// StatsSwitchLogs GET /proxy/stats/switch-logs
func (h *ProxyHandler) StatsSwitchLogs(c *gin.Context) {
	if h.chUnavailable(c) {
		return
	}
	proxyID := 0
	if c.Query("proxyId") != "" {
		parsedProxyID, err := strconv.Atoi(c.Query("proxyId"))
		if err != nil {
			response.Fail(c, "参数校验失败")
			return
		}
		proxyID = parsedProxyID
	}
	switchSource := c.Query("switchSource")
	contextKey := c.Query("contextKey")
	pageSize, err := strconv.Atoi(c.DefaultQuery("pageSize", "50"))
	if err != nil {
		response.Fail(c, "参数校验失败")
		return
	}
	pageNum, err := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	if err != nil {
		response.Fail(c, "参数校验失败")
		return
	}
	if pageSize < 1 {
		pageSize = 50
	}
	if pageNum < 1 {
		pageNum = 1
	}
	offset := (pageNum - 1) * pageSize
	data, err := h.StatsCH.ForTenant(tenant.TenantFilter(c)).QuerySwitchLogs(proxyID, switchSource, contextKey, pageSize, offset)
	if err != nil {
		response.FailStatus(c, 503, 503, "ClickHouse 统计服务不可用")
		return
	}
	response.Ok(c, data)
}

// LatencyTrend GET /proxy/:id/latency-trend
func (h *ProxyHandler) LatencyTrend(c *gin.Context) {
	if h.chUnavailable(c) {
		return
	}
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	timeRange := c.DefaultQuery("timeRange", "1h")
	contextKey := c.Query("contextKey")
	data, err := h.StatsCH.ForTenant(tenant.TenantFilter(c)).QueryLatencyTrend(id, timeRange, contextKey)
	if err != nil {
		response.FailStatus(c, 503, 503, "ClickHouse 统计服务不可用")
		return
	}
	response.Ok(c, data)
}

// ContextHistory GET /proxy/:id/context-history
func (h *ProxyHandler) ContextHistory(c *gin.Context) {
	if h.chUnavailable(c) {
		return
	}
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	timeRange := c.DefaultQuery("timeRange", "1h")
	data, err := h.StatsCH.ForTenant(tenant.TenantFilter(c)).QueryContextHistory(id, timeRange)
	if err != nil {
		response.FailStatus(c, 503, 503, "ClickHouse 统计服务不可用")
		return
	}
	response.Ok(c, data)
}

// ========== TLS 指纹配置 ==========

// ListTlsProfiles GET /proxy/tls-profiles/list
func (h *ProxyHandler) ListTlsProfiles(c *gin.Context) {
	var profiles []proxymodel.TlsFingerprintProfile
	if err := h.pool(c).ProfileQuery().Order("sort ASC, id ASC").Find(&profiles).Error; err != nil {
		response.Fail(c, "查询失败: "+err.Error())
		return
	}
	response.Ok(c, map[string]interface{}{"rows": profiles})
}

// GetTlsProfile GET /proxy/tls-profiles/:id
func (h *ProxyHandler) GetTlsProfile(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	var profile proxymodel.TlsFingerprintProfile
	if err := h.pool(c).ProfileQuery().Where("id = ?", id).First(&profile).Error; err != nil {
		proxyFailure(c, err, "查询失败")
		return
	}
	response.Ok(c, profile)
}

// CreateTlsProfile POST /proxy/tls-profiles
func (h *ProxyHandler) CreateTlsProfile(c *gin.Context) {
	var profile proxymodel.TlsFingerprintProfile
	if err := c.ShouldBindJSON(&profile); err != nil {
		response.Fail(c, "参数校验失败: "+err.Error())
		return
	}
	if profile.Name == "" {
		response.ValidationFailed(c, "名称不能为空")
		return
	}
	now := time.Now()
	profile.ID = 0
	profile.TenantID = h.pool(c).TenantID()
	profile.IsBuiltin = 0
	profile.Status = 1
	ft := types.FlexTime{now}
	profile.CreateTime = &ft
	profile.UpdateTime = &ft
	if err := h.pool(c).DB.Select("tenant_id", "name", "description", "ciphers", "ecdh_curve", "sigalgs", "alpn_protocols", "min_version", "max_version", "is_builtin", "status", "sort", "create_time", "update_time").Create(&profile).Error; err != nil {
		response.Fail(c, "创建失败: "+err.Error())
		return
	}
	notifyTlsChanged()
	response.Created(c, map[string]interface{}{"id": profile.ID, "message": "创建成功"})
}

// UpdateTlsProfile PUT /proxy/tls-profiles/:id
func (h *ProxyHandler) UpdateTlsProfile(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	var req map[string]interface{}
	if err := c.ShouldBindJSON(&req); err != nil {
		response.Fail(c, "参数校验失败")
		return
	}
	var existing proxymodel.TlsFingerprintProfile
	if err := h.pool(c).Query().First(&existing, id).Error; err != nil {
		proxyFailure(c, err, "查询失败")
		return
	}
	updates := camelToSnakeMap(req)
	updates["update_time"] = time.Now()
	delete(updates, "id")
	delete(updates, "is_builtin")
	delete(updates, "create_time")
	delete(updates, "tenant_id")
	delete(updates, "tenantId")
	// JSON 列必须序列化为字符串（GORM raw map Updates 不会自动序列化）
	for _, jsonCol := range []string{"alpn_protocols", "cipher_suites", "supported_versions", "extensions", "cert_compression_algos", "key_shares", "signature_algorithms", "supported_groups"} {
		if v, ok := updates[jsonCol]; ok && v != nil {
			b, _ := json.Marshal(v)
			updates[jsonCol] = string(b)
		}
	}
	if err := h.pool(c).Query().Model(&proxymodel.TlsFingerprintProfile{}).Where("id = ?", id).Updates(updates).Error; err != nil {
		response.Fail(c, "更新失败: "+err.Error())
		return
	}
	notifyTlsChanged()
	response.Ok(c, map[string]interface{}{"message": "更新成功"})
}

// DeleteTlsProfile DELETE /proxy/tls-profiles/:id
func (h *ProxyHandler) DeleteTlsProfile(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	var profile proxymodel.TlsFingerprintProfile
	if err := h.pool(c).Query().Where("id = ?", id).First(&profile).Error; err != nil {
		proxyFailure(c, err, "查询失败")
		return
	}
	if profile.IsBuiltin == 1 {
		response.Fail(c, "内置配置不可删除")
		return
	}
	if err := h.pool(c).Query().Delete(&proxymodel.TlsFingerprintProfile{}, id).Error; err != nil {
		response.Fail(c, "删除失败: "+err.Error())
		return
	}
	notifyTlsChanged()
	response.Ok(c, map[string]interface{}{"message": "删除成功"})
}

// notifyTlsChanged 广播 TLS 指纹变更：INCR 版本号 + PUBLISH 信号频道（对齐 NestJS notifyChanged）
// 各后端订阅方收到后全量 reload，丢消息由版本轮询兜底
func notifyTlsChanged() {
	if rds.Client == nil {
		return
	}
	ctx := context.Background()
	version, err := rds.Client.Incr(ctx, proxyrediskey.TlsFingerprintVersionKey).Result()
	if err != nil {
		return
	}
	rds.Client.Publish(ctx, proxyrediskey.TlsFingerprintChangedChannel, strconv.FormatInt(version, 10))
}

// TestTlsProfile POST /proxy/tls-profiles/test
func (h *ProxyHandler) TestTlsProfile(c *gin.Context) {
	var req TestTlsProfileReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.Fail(c, "参数校验失败")
		return
	}
	if req.Host == "" {
		response.ValidationFailed(c, "host 不能为空")
		return
	}
	if req.Port <= 0 {
		req.Port = 443
	}

	tlsCfg := &tls.Config{
		ServerName:         req.Host,
		InsecureSkipVerify: false,
	}

	if req.ProfileID != nil && *req.ProfileID > 0 {
		var profile proxymodel.TlsFingerprintProfile
		if err := h.pool(c).ProfileQuery().Where("id = ?", *req.ProfileID).First(&profile).Error; err != nil {
			proxyFailure(c, err, "查询失败")
			return
		}
		if profile.MinVersion != nil {
			switch *profile.MinVersion {
			case "TLSv1.2":
				tlsCfg.MinVersion = tls.VersionTLS12
			case "TLSv1.3":
				tlsCfg.MinVersion = tls.VersionTLS13
			}
		}
		if profile.MaxVersion != nil {
			switch *profile.MaxVersion {
			case "TLSv1.2":
				tlsCfg.MaxVersion = tls.VersionTLS12
			case "TLSv1.3":
				tlsCfg.MaxVersion = tls.VersionTLS13
			}
		}
	}

	addr := fmt.Sprintf("%s:%d", req.Host, req.Port)
	dialer := &net.Dialer{Timeout: 10 * time.Second}
	conn, err := tls.DialWithDialer(dialer, "tcp", addr, tlsCfg)
	if err != nil {
		response.Ok(c, map[string]interface{}{
			"error": err.Error(), "protocol": "", "cipher": "", "authorized": false,
		})
		return
	}
	defer conn.Close()

	state := conn.ConnectionState()
	protocol := ""
	switch state.Version {
	case tls.VersionTLS10:
		protocol = "TLSv1.0"
	case tls.VersionTLS11:
		protocol = "TLSv1.1"
	case tls.VersionTLS12:
		protocol = "TLSv1.2"
	case tls.VersionTLS13:
		protocol = "TLSv1.3"
	}
	cipher := tls.CipherSuiteName(state.CipherSuite)

	response.Ok(c, map[string]interface{}{
		"protocol":   protocol,
		"cipher":     cipher,
		"authorized": len(state.PeerCertificates) > 0 && state.PeerCertificates[0].IsCA == false,
	})
}

// ========== 压测 ==========

// StressTestStart POST /proxy/stress-test — 启动压测任务，返回 taskId + ticket
func (h *ProxyHandler) StressTestStart(c *gin.Context) {
	var req svc.StressTestRequest
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if req.ProxyID <= 0 {
		response.Fail(c, "proxyId 必填")
		return
	}
	taskID, ticket, err := h.StressTaskMgr.StartTask(c.Request.Context(), h.pool(c).TenantID(), req)
	if err != nil {
		proxyFailure(c, err, err.Error())
		return
	}
	response.Ok(c, map[string]interface{}{"taskId": taskID, "ticket": ticket})
}

// StressTestStream GET /proxy/stress-test/stream/:taskId — SSE 流式推送进度
func (h *ProxyHandler) StressTestStream(c *gin.Context) {
	taskID := c.Param("taskId")
	h.StressTaskMgr.StreamSSE(c, taskID)
}

// StressTestStop POST /proxy/stress-test/stop/:taskId — 停止压测任务
func (h *ProxyHandler) StressTestStop(c *gin.Context) {
	taskID := c.Param("taskId")
	if err := h.StressTaskMgr.StopTask(h.pool(c).TenantID(), taskID); err != nil {
		proxyFailure(c, err, err.Error())
		return
	}
	response.Ok(c, map[string]interface{}{"message": "已停止"})
}

// StressTestTargets GET /proxy/stress-test/targets — 获取预设目标列表
func (h *ProxyHandler) StressTestTargets(c *gin.Context) {
	response.Ok(c, h.StressSvc.GetPresetTargets())
}

// StressTestTasks GET /proxy/stress-test/tasks — 获取运行中的压测任务列表
func (h *ProxyHandler) StressTestTasks(c *gin.Context) {
	response.Ok(c, h.StressTaskMgr.ListRunningTasks(h.pool(c).TenantID()))
}

// ========== 传输层配置 ==========

// GetTransportConfig GET /proxy/config/transport
// 对齐 NestJS: 从 biz_proxy_config 读取，config_key='transport'
func (h *ProxyHandler) GetTransportConfig(c *gin.Context) {
	var config proxymodel.ProxyConfig
	if err := h.pool(c).ConfigQuery().Where("config_key = ?", "transport").First(&config).Error; err != nil {
		if !errors.Is(err, gorm.ErrRecordNotFound) {
			response.Fail(c, "查询失败: "+err.Error())
			return
		}
		response.Ok(c, map[string]interface{}{})
		return
	}
	if config.ConfigJSON != nil {
		response.Ok(c, config.ConfigJSON)
	} else {
		response.Ok(c, map[string]interface{}{})
	}
}

// UpdateTransportConfig PUT /proxy/config/transport
// 对齐 NestJS: 写入 biz_proxy_config，config_key='transport'
func (h *ProxyHandler) UpdateTransportConfig(c *gin.Context) {
	var req map[string]interface{}
	if err := c.ShouldBindJSON(&req); err != nil {
		response.Fail(c, "参数校验失败")
		return
	}
	if err := h.pool(c).ValidateTransportConfig(req); err != nil {
		proxyFailure(c, err, "传输配置无效")
		return
	}
	var config proxymodel.ProxyConfig
	now := time.Now().UTC()
	if err := h.pool(c).ConfigQuery().Where("config_key = ?", "transport").First(&config).Error; err == nil {
		sanitized := svc.SanitizeTransportConfig(req)
		if err := h.pool(c).ConfigQuery().Model(&proxymodel.ProxyConfig{}).Where("id = ?", config.ID).
			Updates(map[string]interface{}{
				"config_json": sanitized,
				"update_time": now,
			}).Error; err != nil {
			response.Fail(c, "更新失败")
			return
		}
	} else {
		if !errors.Is(err, gorm.ErrRecordNotFound) {
			response.Fail(c, "查询失败")
			return
		}
		sanitized := svc.SanitizeTransportConfig(req)
		row := &proxymodel.ProxyConfig{
			ConfigKey:   "transport",
			ConfigValue: strPtr(""),
			Description: strPtr("传输层配置"),
			ConfigJSON:  sanitized,
		}
		row.CreateTime = types.FlexTime{now}
		row.UpdateTime = types.FlexTime{now}
		row.TenantID = h.pool(c).TenantID()
		if err := h.pool(c).DB.Create(row).Error; err != nil {
			response.Fail(c, "更新失败")
			return
		}
	}
	if h.RuntimeSvc != nil {
		h.RuntimeSvc.ReloadTransportConfig(h.pool(c).TenantID(), svc.SanitizeTransportConfig(req))
	}
	response.Ok(c, map[string]interface{}{"message": "更新成功"})
}

func strPtr(s string) *string { return &s }
