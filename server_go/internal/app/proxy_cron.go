package app

import (
	"context"
	"time"

	"server_go/internal/base/rediskey"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
)

var proxyCronLog = logger.Named("ProxyCron")

// proxyRuntimeDriver 是 ProxyRuntimeService 的周期方法子集（避免直接依赖 service 包的具体类型）
type proxyRuntimeDriver interface {
	SyncStatsToRedis()
	RefreshRuntimeStates()
	FlushStatsToClickHouse()
	SyncProxyStatsToMySQL()
	CheckVersionDrift()
	BackupBindingsToDB()
}

type proxyHealthDriver interface {
	CronCheckAllProxies()
}

// proxyCron 代理池定时任务驱动（qadmin Go 无 CronManager，用 time.Ticker 自驱）
//
// 两类任务：
//   - per-instance（每实例各跑一份，不加锁）：刷新本地运行态 / flush 本实例的统计 ring buffer
//   - global-once（全后端每分钟仅一个实例执行，分布式锁）：MySQL 增量回写 / 版本漂移 / 绑定回写 / 健康检查
//
// global-once 锁 key = qadmin:lock:cron:{jobName}:{unixMinute}，SET NX PX90s，跨后端契约（与 NestJS/其它后端互斥）
type proxyCron struct {
	runtime proxyRuntimeDriver
	health  proxyHealthDriver
	stop    chan struct{}
}

func newProxyCron(runtime proxyRuntimeDriver, health proxyHealthDriver) *proxyCron {
	return &proxyCron{runtime: runtime, health: health, stop: make(chan struct{})}
}

// safeCall recover 包裹单次调用，防止 panic 杀死 ticker goroutine
func safeCall(name string, fn func()) {
	defer func() {
		if r := recover(); r != nil {
			proxyCronLog.Errorf("[ProxyCron] %s panic: %v", name, r)
		}
	}()
	fn()
}

// runLockedPerMinute 抢当前分钟的跨后端锁，抢到才执行（全后端每分钟仅一个实例跑）
func (p *proxyCron) runLockedPerMinute(jobName string, fn func()) {
	unixMinute := time.Now().Unix() / 60
	lockKey := rediskey.CronGlobalOnceLock(jobName, unixMinute)
	ctx := context.Background()
	err := rds.WithLock(ctx, rds.Client, lockKey, 90*time.Second, func(_ context.Context) error {
		safeCall(jobName, fn)
		return nil
	})
	if err != nil && err != rds.ErrLockNotAcquired {
		proxyCronLog.Errorf("[ProxyCron] %s lock=%s 执行错误: %v", jobName, lockKey, err)
	}
}

// Start 启动各周期 goroutine
func (p *proxyCron) Start() {
	// 5s：本实例运行态同步 + 周期刷新（每实例各跑，不加锁）
	go p.tick(5*time.Second, func() {
		safeCall("syncStatsToRedis", p.runtime.SyncStatsToRedis)
		safeCall("refreshRuntimeStates", p.runtime.RefreshRuntimeStates)
	})
	// 10s：本实例 ClickHouse 统计 flush（每实例各 flush 自己的 ring buffer，不加锁）
	go p.tick(10*time.Second, func() {
		safeCall("flushStatsToClickHouse", p.runtime.FlushStatsToClickHouse)
	})
	// 60s：全后端每分钟仅一个实例执行的 global-once 任务（分布式锁）
	go p.tick(60*time.Second, func() {
		p.runLockedPerMinute("proxy.syncStatsToMySQL", p.runtime.SyncProxyStatsToMySQL)
		// 版本漂移对账对齐 llysc 每 5 分钟一次（idempotent，仅在分钟数能被 5 整除时跑）
		if time.Now().Unix()/60%5 == 0 {
			p.runLockedPerMinute("proxy.checkVersionDrift", p.runtime.CheckVersionDrift)
		}
		p.runLockedPerMinute("proxy.backupBindingsToDB", p.runtime.BackupBindingsToDB)
	})
	// 120s：全后端健康检查（global-once，分布式锁，对齐 llysc 每 2 分钟）
	go p.tick(120*time.Second, func() {
		p.runLockedPerMinute("proxy.cronCheckAllProxies", p.health.CronCheckAllProxies)
	})
	proxyCronLog.Info("[ProxyCron] 代理池定时任务驱动已启动")
}

// tick 固定间隔执行 fn，直到 Stop
func (p *proxyCron) tick(interval time.Duration, fn func()) {
	ticker := time.NewTicker(interval)
	defer ticker.Stop()
	for {
		select {
		case <-p.stop:
			return
		case <-ticker.C:
			fn()
		}
	}
}

// Stop 停止所有 ticker goroutine
func (p *proxyCron) Stop() {
	close(p.stop)
	proxyCronLog.Info("[ProxyCron] 代理池定时任务驱动已停止")
}
