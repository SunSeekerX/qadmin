package tenant

import (
	"github.com/gin-gonic/gin"

	"server_go/config"
)

// 租户上下文，等价 NestJS tenant_context（AsyncLocalStorage）。
// Go 无 ALS，按请求维度存于 *gin.Context（中间件建立、Guard 回填、service 读取）。
// 跨 goroutine 的后台任务用 NewDetached 显式携带租户号。

const (
	ctxKeyTenantID = "__tenant_id"
	ctxKeyIgnore   = "__tenant_ignore"
	// SystemTenantID 系统租户（平台超管所在），始终合法、可跨租户
	SystemTenantID = 0
)

// IsEnabled 多租户是否开启（关闭时全站退化为系统租户 0，不做隔离）
func IsEnabled() bool {
	return config.C.App.TenantEnable
}

// GetTenantID 取当前请求租户号；第二返回值表示上下文是否存在租户号
func GetTenantID(c *gin.Context) (int, bool) {
	if c == nil {
		return 0, false
	}
	v, ok := c.Get(ctxKeyTenantID)
	if !ok {
		return 0, false
	}
	id, ok := v.(int)
	return id, ok
}

// SetTenantID 设置当前请求租户号（Guard 从 JWT 回填）
func SetTenantID(c *gin.Context, tenantID int) {
	if c != nil {
		c.Set(ctxKeyTenantID, tenantID)
	}
}

// IsIgnore 当前请求是否忽略租户过滤
func IsIgnore(c *gin.Context) bool {
	if c == nil {
		return false
	}
	v, ok := c.Get(ctxKeyIgnore)
	return ok && v == true
}

// SetIgnore 设置/清除忽略租户过滤（@TenantIgnore 接口与系统级任务）
func SetIgnore(c *gin.Context, ignore bool) {
	if c != nil {
		c.Set(ctxKeyIgnore, ignore)
	}
}
