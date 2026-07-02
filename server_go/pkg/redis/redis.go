package rds

import (
	"context"
	"fmt"

	"github.com/go-redis/redis/v8"

	"server_go/config"
)

var Client *redis.Client

func Init(cfg config.RedisConfig) {
	Client = redis.NewClient(&redis.Options{
		Addr:     fmt.Sprintf("%s:%d", cfg.Host, cfg.Port),
		Password: cfg.Password,
		DB:       cfg.DB,
	})
	if err := Client.Ping(context.Background()).Err(); err != nil {
		panic(fmt.Sprintf("failed to connect redis: %v", err))
	}
	// 慢命令监控 hook（对齐 NestJS redis_timing.hook，仅本进程生效，不影响共享 Redis）
	Client.AddHook(redisTimingHook{})
}
