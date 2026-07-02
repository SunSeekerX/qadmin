// 性能埋点服务：检测慢请求、事件循环卡顿、GC 暂停、Redis 慢操作
import { Injectable, Logger, OnModuleInit, OnModuleDestroy } from '@nestjs/common'
import { InjectRedis } from '@nestjs-modules/ioredis'
import Redis from 'ioredis'
import { PerformanceObserver, monitorEventLoopDelay, type IntervalHistogram } from 'node:perf_hooks'

import { installRedisTimingHook } from './redis_timing.hook'

// ========== 服务 ==========

@Injectable()
export class PerfTracerService implements OnModuleInit, OnModuleDestroy {
  private readonly logger = new Logger('PerfTracer')

  // 事件循环延迟检测
  private elHistogram: IntervalHistogram | null = null
  private elCheckTimer: ReturnType<typeof setInterval> | null = null

  // GC 监听
  private gcObserver: PerformanceObserver | null = null

  // 配置
  private readonly EL_CHECK_INTERVAL = 10_000
  private readonly EL_P99_WARN_MS = 50
  private readonly GC_PAUSE_WARN_MS = 50
  private readonly SLOW_REQUEST_SELF_MS = 20 // self 耗时超过此值打 warn

  constructor(@InjectRedis() private readonly redis: Redis) {}

  get slowRequestThreshold(): number { return this.SLOW_REQUEST_SELF_MS }

  onModuleInit(): void {
    this.startEventLoopMonitor()
    this.startGcMonitor()
    installRedisTimingHook(this.redis)
  }

  onModuleDestroy(): void {
    if (this.elCheckTimer) clearInterval(this.elCheckTimer)
    if (this.elHistogram) this.elHistogram.disable()
    if (this.gcObserver) this.gcObserver.disconnect()
  }

  // ========== 事件循环延迟 ==========

  private startEventLoopMonitor(): void {
    this.elHistogram = monitorEventLoopDelay({ resolution: 20 })
    this.elHistogram.enable()

    this.elCheckTimer = setInterval(() => {
      if (!this.elHistogram) return
      const p99 = this.elHistogram.percentile(99) / 1e6
      const p999 = this.elHistogram.percentile(99.9) / 1e6
      const max = this.elHistogram.max / 1e6
      if (p99 > this.EL_P99_WARN_MS) {
        this.logger.warn(`[EventLoop] p99=${p99.toFixed(1)}ms p999=${p999.toFixed(1)}ms max=${max.toFixed(1)}ms`)
      }
      this.elHistogram.reset()
    }, this.EL_CHECK_INTERVAL)
  }

  // ========== GC 暂停 ==========

  private startGcMonitor(): void {
    try {
      this.gcObserver = new PerformanceObserver((list) => {
        for (const entry of list.getEntries()) {
          if (entry.duration > this.GC_PAUSE_WARN_MS) {
            const kind = (entry as any).detail?.kind === 2 ? 'major' : (entry as any).detail?.kind === 1 ? 'minor' : `kind=${(entry as any).detail?.kind}`
            this.logger.warn(`[GC] ${kind} pause=${entry.duration.toFixed(1)}ms`)
          }
        }
      })
      this.gcObserver.observe({ entryTypes: ['gc'] })
    } catch {
      this.logger.debug('[GC] observer 不可用（需 --expose-gc 或 Node 16+）')
    }
  }

  // ========== 慢请求日志 ==========

  logSlowRequest(detail: string): void {
    this.logger.warn(`[SlowRequest] ${detail}`)
  }

  // ========== 异步任务池积压检测 ==========

  checkPoolBackpressure(pools: Array<{ name: string; running: number; queued: number; maxConcurrency: number; maxQueueSize: number; dropped: number }>): void {
    for (const pool of pools) {
      if (pool.queued > pool.maxQueueSize * 0.8) {
        this.logger.warn(`[AsyncPool:${pool.name}] backpressure queue=${pool.queued}/${pool.maxQueueSize} running=${pool.running}/${pool.maxConcurrency} dropped=${pool.dropped}`)
      }
    }
  }

  // ========== 获取当前 EL 延迟快照（供外部 API 查询） ==========

  getEventLoopStats(): { p50: number; p95: number; p99: number; max: number } | null {
    if (!this.elHistogram) return null
    return {
      p50: +(this.elHistogram.percentile(50) / 1e6).toFixed(2),
      p95: +(this.elHistogram.percentile(95) / 1e6).toFixed(2),
      p99: +(this.elHistogram.percentile(99) / 1e6).toFixed(2),
      max: +(this.elHistogram.max / 1e6).toFixed(2),
    }
  }
}
