package middleware

// RepeatSubmitGuard 防重复提交中间件
// 对标 NestJS RepeatSubmitGuard (guards.ts:141-167)
// 同一用户+方法+路径+body+query hash 在 interval 内只允许提交一次

import (
	"bytes"
	"context"
	"crypto/md5"
	"encoding/hex"
	"fmt"
	"io"
	"time"

	"github.com/gin-gonic/gin"
	"github.com/go-redis/redis/v8"

	"server_go/internal/base/rediskey"
	rds "server_go/pkg/redis"
	"server_go/pkg/response"
)

// RepeatSubmit 防重复提交: interval 秒内相同请求被拒绝
func RepeatSubmit(interval int) gin.HandlerFunc {
	ttl := time.Duration(interval) * time.Second
	return func(c *gin.Context) {
		if c.GetBool("public") {
			c.Next()
			return
		}

		userID, _ := c.Get(CtxUserID)
		uid, _ := userID.(int)
		method := c.Request.Method
		path := c.Request.URL.Path

		// 读取 body 并恢复
		bodyBytes, err := io.ReadAll(c.Request.Body)
		if err != nil {
			response.Fail(c, "请求校验失败")
			c.Abort()
			return
		}
		c.Request.Body = io.NopCloser(bytes.NewReader(bodyBytes))

		// 对齐 NestJS: hash body + query（不只是 body）
		data := fmt.Sprintf("%s%s%s%s", method, path, string(bodyBytes), c.Request.URL.RawQuery)
		h := md5.Sum([]byte(data))
		dataHash := hex.EncodeToString(h[:])

		key := rediskey.AdminRepeatSubmit(fmt.Sprintf("%d:%s:%s", uid, method, path))
		ctx := context.Background()

		// 检查是否存在
		stored, err := rds.Client.Get(ctx, key).Result()
		if err != nil && err != redis.Nil {
			response.Fail(c, "请求校验失败")
			c.Abort()
			return
		}
		if err == nil && stored == dataHash {
			response.Fail(c, "请求过于频繁，请稍后重试")
			c.Abort()
			return
		}

		// 缓存当前请求
		if err := rds.Client.Set(ctx, key, dataHash, ttl).Err(); err != nil {
			response.Fail(c, "请求校验失败")
			c.Abort()
			return
		}
		c.Next()
	}
}
