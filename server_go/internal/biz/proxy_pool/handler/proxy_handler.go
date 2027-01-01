package proxyhandler

import (
	"errors"
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/internal/base/middleware"
	"server_go/internal/base/tenant"
	proxymodel "server_go/internal/biz/proxy_pool/model"
	svc "server_go/internal/biz/proxy_pool/service"
	"server_go/pkg/i18n"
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


func strPtr(s string) *string { return &s }
