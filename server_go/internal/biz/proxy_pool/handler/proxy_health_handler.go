package proxyhandler

import (
	"errors"
	"strconv"
	"time"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/internal/base/tenant"
	proxymodel "server_go/internal/biz/proxy_pool/model"
	svc "server_go/internal/biz/proxy_pool/service"
	"server_go/pkg/response"
	"server_go/pkg/types"
)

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

