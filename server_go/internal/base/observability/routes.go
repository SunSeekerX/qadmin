package observability

import (
	"database/sql"
	"fmt"
	"github.com/gin-gonic/gin"
	"github.com/go-redis/redis/v8"
	"gorm.io/gorm"
	"os"
	"server_go/internal/base/middleware"
	"server_go/internal/base/rediskey"
)

func RegisterRoutes(api, auth *gin.RouterGroup, db *gorm.DB, redisClient *redis.Client, ch *sql.DB) func() {
	storage = &logStorage{db: ch}
	access := newAPIAccessService(db, redisClient, fmt.Sprintf("%d_go", os.Getpid()))
	errors := newAPIErrorService(redisClient)
	a := &apiAccessHandler{access}
	e := &apiErrorHandler{errors}
	perm := func(p string) gin.HandlerFunc { return middleware.RequiresPermissions([]string{p}, "OR") }
	auth.GET("/monitor/api-access/logs", perm("monitor:api_access:list"), a.list)
	auth.GET("/monitor/api-access/config", perm("monitor:api_access:list"), a.getConfig)
	auth.PUT("/monitor/api-access/config", perm("monitor:api_access:edit"), middleware.OperationLog(db, "API访问监控", "3"), a.saveConfig)
	auth.POST("/monitor/api-access/logs/batch-delete", perm("monitor:api_access:edit"), middleware.OperationLog(db, "API访问日志", "4"), a.deleteLogs)
	auth.DELETE("/monitor/api-access/logs", perm("monitor:api_access:edit"), middleware.OperationLog(db, "API访问日志", "9"), a.clearLogs)
	api.POST("/monitor/errors/client-events", middleware.Public(), clientThrottle(redisClient), e.ingest)
	auth.GET("/monitor/errors/logs", perm("monitor:errors:list"), e.list)
	auth.POST("/monitor/errors/logs/batch-delete", perm("monitor:errors:edit"), middleware.OperationLog(db, "错误日志", "4"), e.deleteLogs)
	auth.DELETE("/monitor/errors/logs", perm("monitor:errors:edit"), middleware.OperationLog(db, "错误日志", "9"), e.clearLogs)
	return func() { access.close(); errors.close() }
}
func clientThrottle(client *redis.Client) gin.HandlerFunc {
	return func(c *gin.Context) {
		key := rediskey.ObservabilityClientThrottle(c.ClientIP())
		result, err := client.Eval(c.Request.Context(), `local n=redis.call('INCR',KEYS[1]);if n==1 then redis.call('EXPIRE',KEYS[1],60) end;return n`, []string{key}).Int()
		if err != nil {
			monitorLog.Errorf("前端错误限流失败: %+v", err)
			c.AbortWithStatusJSON(503, gin.H{"code": 503, "msg": "暂时无法接收错误日志"})
			return
		}
		if result > 30 {
			c.AbortWithStatusJSON(429, gin.H{"code": 429, "msg": "请求过于频繁"})
			return
		}
		c.Next()
	}
}
