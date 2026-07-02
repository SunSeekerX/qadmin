package rds

import (
	"context"
	"fmt"
	"os"
	"strconv"
	"strings"
	"time"

	"github.com/go-redis/redis/v8"

	"server_go/pkg/logger"
)

var slowLog = logger.Named("Redis:slow")

// 慢命令阈值：从环境变量读取（对齐 NestJS env.redisSlowThresholdMs / redisSlowPipelineTotalMs，默认 200/500）
var (
	slowThreshold     = time.Duration(envIntDefault("REDIS_SLOW_THRESHOLD_MS", 200)) * time.Millisecond     // 单命令/pipeline 均摊超此值打日志
	slowPipelineTotal = time.Duration(envIntDefault("REDIS_SLOW_PIPELINE_TOTAL_MS", 500)) * time.Millisecond // pipeline 总耗时超此值打日志（大批量卡业务）
)

func envIntDefault(key string, def int) int {
	if v := strings.TrimSpace(os.Getenv(key)); v != "" {
		if n, err := strconv.Atoi(v); err == nil {
			return n
		}
	}
	return def
}

// 需要监控的命令（排除 subscribe/psubscribe 等长连接命令；pipeline/multi 走 pipeline hook）
var monitoredCommands = map[string]bool{
	"get": true, "set": true, "del": true, "hget": true, "hset": true, "hgetall": true, "hdel": true, "hincrby": true, "hincrbyfloat": true,
	"lpush": true, "rpush": true, "lrange": true, "ltrim": true, "llen": true,
	"sadd": true, "srem": true, "smembers": true, "sismember": true, "scard": true,
	"zadd": true, "zrem": true, "zrange": true, "zrangebyscore": true, "zcard": true,
	"eval": true, "evalsha": true, "expire": true, "ttl": true, "exists": true, "keys": true, "scan": true,
	"mget": true, "mset": true,
}

type timingHookCtxKey struct{}

// redisTimingHook 实现 go-redis v8 Hook 接口，监控慢命令（对齐 NestJS redis_timing.hook.ts）
// 单命令：超阈值打日志；pipeline：均摊超阈值 OR 总耗时超绝对阈值才打，附命令组成
type redisTimingHook struct{}

func (redisTimingHook) BeforeProcess(ctx context.Context, cmd redis.Cmder) (context.Context, error) {
	if !monitoredCommands[cmd.Name()] {
		return ctx, nil
	}
	return context.WithValue(ctx, timingHookCtxKey{}, time.Now()), nil
}

func (redisTimingHook) AfterProcess(ctx context.Context, cmd redis.Cmder) error {
	start, ok := ctx.Value(timingHookCtxKey{}).(time.Time)
	if !ok {
		return nil
	}
	elapsed := time.Since(start)
	if elapsed > slowThreshold {
		firstArg := ""
		if args := cmd.Args(); len(args) > 1 {
			firstArg = truncateArg(args[1], 80)
		}
		slowLog.Warnf("%s %s %.1fms", cmd.Name(), firstArg, float64(elapsed.Microseconds())/1000.0)
	}
	return nil
}

func (redisTimingHook) BeforeProcessPipeline(ctx context.Context, cmds []redis.Cmder) (context.Context, error) {
	return context.WithValue(ctx, timingHookCtxKey{}, time.Now()), nil
}

func (redisTimingHook) AfterProcessPipeline(ctx context.Context, cmds []redis.Cmder) error {
	start, ok := ctx.Value(timingHookCtxKey{}).(time.Time)
	if !ok || len(cmds) == 0 {
		return nil
	}
	elapsed := time.Since(start)
	count := len(cmds)
	avg := elapsed / time.Duration(count)
	// 双重判断：均摊超阈值（单条慢） OR 总耗时超绝对阈值（大批量卡业务）
	if avg > slowThreshold || elapsed > slowPipelineTotal {
		counts := make(map[string]int)
		for _, c := range cmds {
			counts[c.Name()]++
		}
		parts := make([]string, 0, len(counts))
		for name, n := range counts {
			parts = append(parts, fmt.Sprintf("%s:%d", name, n))
		}
		slowLog.Warnf("pipeline %d cmds %.1fms (avg %.1fms/cmd) [%s]",
			count, float64(elapsed.Microseconds())/1000.0, float64(avg.Microseconds())/1000.0, strings.Join(parts, " "))
	}
	return nil
}

func truncateArg(arg interface{}, max int) string {
	s := fmt.Sprintf("%v", arg)
	if len(s) > max {
		return s[:max]
	}
	return s
}
