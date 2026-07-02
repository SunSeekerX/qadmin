package middleware

// Throttle 全局限流中间件（Redis 版，多实例共享计数）
// 对标 NestJS CustomThrottlerGuard (shared.module.ts:78 — 120 req/60s)
// 固定窗口计数器，按「接口(方法+路由) + IP」限流，Redis INCR + EXPIRE

import (
	"context"
	"net/http"
	"time"

	"github.com/gin-gonic/gin"

	"server_go/config"
	"server_go/internal/base/rediskey"
	rds "server_go/pkg/redis"
	"server_go/pkg/response"
)

// Throttle 限流: 同一「接口(方法+路由) + IP」在 windowSec 秒内最多 limit 次请求。
// key 含 FullPath，故全局挂载时同一 IP 跨不同接口各自独立计数，对齐 NestJS
// @nestjs/throttler 的 generateKey(class+handler+IP)
func Throttle(limit int, windowSec int) gin.HandlerFunc {
	return func(c *gin.Context) {
		if config.C.App.Env == "development" {
			c.Next()
			return
		}

		ip := c.ClientIP()
		key := rediskey.AdminThrottle(ip)
		ctx := context.Background()

		count, err := rds.Client.Incr(ctx, key).Result()
		if err != nil {
			c.Next()
			return
		}
		if count == 1 {
			rds.Client.Expire(ctx, key, time.Duration(windowSec)*time.Second)
		}

		if count > int64(limit) {
			c.AbortWithStatusJSON(http.StatusTooManyRequests, response.Result{
				Code: http.StatusTooManyRequests,
				Msg:  "请求过于频繁，请稍后重试",
			})
			return
		}

		c.Next()
	}
}
