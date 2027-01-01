package proxyhandler

import (
	"strconv"

	"github.com/gin-gonic/gin"

	proxymodel "server_go/internal/biz/proxy_pool/model"
	svc "server_go/internal/biz/proxy_pool/service"
	"server_go/pkg/response"
	"server_go/pkg/types"
)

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

