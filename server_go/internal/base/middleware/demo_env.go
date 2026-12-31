package middleware

// DemoEnvironmentGuard 演示环境守卫
// 对标 NestJS DemoEnvironmentGuard
// 演示环境下只允许 GET 请求及登录、退出和会话心跳。

import (
	"strings"

	"github.com/gin-gonic/gin"

	"server_go/config"
	"server_go/pkg/response"
)

// DemoEnvGuard 演示环境限制写操作
func DemoEnvGuard() gin.HandlerFunc {
	return func(c *gin.Context) {
		if !config.C.App.IsDemoEnv {
			c.Next()
			return
		}
		// GET 请求放行
		if c.Request.Method == "GET" {
			c.Next()
			return
		}
		path := c.Request.URL.Path
		if strings.HasSuffix(path, "/login") || strings.HasSuffix(path, "/logout") ||
			(c.Request.Method == "POST" && strings.HasSuffix(path, "/session/heartbeat")) {
			c.Next()
			return
		}
		response.Fail(c, "演示环境，不允许操作")
		c.Abort()
	}
}
