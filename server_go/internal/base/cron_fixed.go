package base

import (
	"context"
	"encoding/json"
	"time"

	"github.com/go-redis/redis/v8"

	"server_go/config"
	"server_go/internal/base/apilog"
	"server_go/internal/base/rediskey"
	svc "server_go/internal/base/service"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
)

var fixedCronLog = logger.Named("SystemCron")

// fixedJob 一个内置周期任务（标准 5 段 cron，按 BIZ_TIMEZONE 触发）
type fixedJob struct {
	name    string
	cron    string
	lockKey string
	ttl     time.Duration
	fn      func() error
}

// systemCron 内置固定定时任务驱动（对齐 NestJS 的 @Cron 固定任务：apiLogCleanup / 资源采集）
// 锁 key 用 CronTrackerLock(name) 对齐 NestJS trackWithLock，withLock 抢到才执行，跨后端互斥
// ticker 对齐分钟边界以缩小与 NestJS @Cron(second=0) 的触发偏差；任务幂等可容忍极少数跨端时钟偏差重跑
type systemCron struct {
	redis     *redis.Client
	jobs      []fixedJob
	stop      chan struct{}
	lastFired map[string]int64
}

func newSystemCron(rdb *redis.Client, apiLogSvc *apilog.ApiLogService, monitorSvc *svc.MonitorService) *systemCron {
	sc := &systemCron{redis: rdb, stop: make(chan struct{}), lastFired: make(map[string]int64)}
	sc.jobs = []fixedJob{
		// 每天 02:00（业务时区）清理过期 API 日志（对齐 NestJS infra.apiLogCleanup / trackWithLock）
		{name: "infra.apiLogCleanup", cron: "0 2 * * *", lockKey: rediskey.CronTrackerLock("infra.apiLogCleanup"), ttl: 5 * time.Minute, fn: func() error { return cleanApiLogs(apiLogSvc) }},
		// 每 6 小时第 15 分采集表大小（对齐 NestJS resource.collectTableSizes / trackWithLock）
		{name: "resource.collectTableSizes", cron: "15 */6 * * *", lockKey: rediskey.CronTrackerLock("resource.collectTableSizes"), ttl: 2 * time.Minute, fn: monitorSvc.CollectTableSizes},
		// 每小时第 30 分采集 Redis 内存（对齐 NestJS resource.collectRedisMemory / trackWithLock）
		{name: "resource.collectRedisMemory", cron: "30 * * * *", lockKey: rediskey.CronTrackerLock("resource.collectRedisMemory"), ttl: 2 * time.Minute, fn: monitorSvc.CollectRedisMemory},
	}
	return sc
}

// 所有固定任务统一按业务时区（BIZ_TIMEZONE）触发
func (j fixedJob) due(now time.Time) bool {
	return svc.CronMatchesMinute(j.cron, now)
}

func (sc *systemCron) Start() {
	go func() {
		wait := time.Until(time.Now().Truncate(time.Minute).Add(time.Minute))
		select {
		case <-sc.stop:
			return
		case <-time.After(wait):
		}
		sc.tick()
		ticker := time.NewTicker(time.Minute)
		defer ticker.Stop()
		for {
			select {
			case <-sc.stop:
				return
			case <-ticker.C:
				sc.tick()
			}
		}
	}()
	fixedCronLog.Info("[SystemCron] 内置定时任务驱动已启动")
}

func (sc *systemCron) Stop() {
	close(sc.stop)
	fixedCronLog.Info("[SystemCron] 内置定时任务驱动已停止")
}

func (sc *systemCron) tick() {
	now := time.Now()
	currentMinute := now.Unix() / 60
	for _, job := range sc.jobs {
		if !job.due(now) {
			continue
		}
		if sc.lastFired[job.name] == currentMinute {
			continue // 本端本分钟已触发，防 ticker 抖动重复
		}
		sc.lastFired[job.name] = currentMinute
		go sc.runLocked(job)
	}
}

func (sc *systemCron) runLocked(job fixedJob) {
	defer func() {
		if r := recover(); r != nil {
			fixedCronLog.Errorf("[SystemCron] %s panic: %v", job.name, r)
		}
	}()
	ctx := context.Background()
	// 跨端禁用检查：监控页禁用任务时全端跳过（对齐 NestJS track 的 disabled 语义）
	// fail-closed：读失败按禁用处理、跳过本次（对齐 NestJS：sismember 抛错则任务不执行），避免 Redis 抖动绕过禁用
	disabled, derr := sc.redis.SIsMember(ctx, rediskey.CronTrackerDisabled, job.name).Result()
	if derr != nil {
		fixedCronLog.Errorf("[SystemCron] %s 读 disabled 失败: %v（按禁用跳过本次）", job.name, derr)
		return
	}
	if disabled {
		fixedCronLog.Debugf("[SystemCron] %s 跳过（监控页已禁用）", job.name)
		return
	}
	err := rds.WithLock(ctx, sc.redis, job.lockKey, job.ttl, func(_ context.Context) error {
		fixedCronLog.Debugf("[SystemCron] %s 开始执行", job.name)
		started := time.Now()
		runErr := job.fn()
		recordCronRun(sc.redis, job.name, started, runErr)
		return runErr
	})
	if err == rds.ErrLockNotAcquired {
		return // 他端已执行
	}
	if err != nil {
		fixedCronLog.Errorf("[SystemCron] %s 执行失败: %v", job.name, err)
	}
}

// recordCronRun 上报 tracker 状态(last_runs + failures)，对齐 NestJS track 的 lastRuns/failures 语义
// 形状对齐 NestJS LastRun：{at,durationMs,success,error?}（成功时不含 error 字段）
func recordCronRun(rdb *redis.Client, name string, startedAt time.Time, runErr error) {
	ctx := context.Background()
	lastRun := struct {
		At         string `json:"at"`
		DurationMs int64  `json:"durationMs"`
		Success    bool   `json:"success"`
		Error      string `json:"error,omitempty"`
	}{
		At:         startedAt.UTC().Format("2006-01-02T15:04:05.000Z"),
		DurationMs: time.Since(startedAt).Milliseconds(),
		Success:    runErr == nil,
	}
	if runErr != nil {
		lastRun.Error = runErr.Error()
	}
	b, _ := json.Marshal(lastRun)
	// 任务本身已执行；tracker 状态写 Redis 失败不算任务失败，但必须记录日志（否则控制面静默丢状态）
	if err := rdb.HSet(ctx, rediskey.CronTrackerLastRuns, name, string(b)).Err(); err != nil {
		fixedCronLog.Errorf("[SystemCron] %s 写 last_runs 失败: %v", name, err)
	}
	var failErr error
	if runErr == nil {
		failErr = rdb.HSet(ctx, rediskey.CronTrackerFailures, name, "0").Err()
	} else {
		failErr = rdb.HIncrBy(ctx, rediskey.CronTrackerFailures, name, 1).Err()
	}
	if failErr != nil {
		fixedCronLog.Errorf("[SystemCron] %s 写 failures 失败: %v", name, failErr)
	}
}

// cleanApiLogs 按保留天数清理访问/错误日志（对齐 NestJS ApiLogCleanupJob，保留天数=0 关闭对应清理）
func cleanApiLogs(s *apilog.ApiLogService) error {
	if days := config.C.App.ApiAccessLogRetentionDays; days > 0 {
		n, err := s.CleanAccessBefore(time.Now().Add(-time.Duration(days) * 24 * time.Hour))
		if err != nil {
			return err
		}
		fixedCronLog.Infof("[SystemCron] apiLogCleanup access deleted=%d", n)
	}
	if days := config.C.App.ApiErrorLogRetentionDays; days > 0 {
		n, err := s.CleanErrorBefore(time.Now().Add(-time.Duration(days) * 24 * time.Hour))
		if err != nil {
			return err
		}
		fixedCronLog.Infof("[SystemCron] apiLogCleanup error deleted=%d", n)
	}
	return nil
}
