package proxyhandler

import (
	"strconv"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/tenant"
	svc "server_go/internal/biz/proxy_pool/service"
	"server_go/pkg/response"
)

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

