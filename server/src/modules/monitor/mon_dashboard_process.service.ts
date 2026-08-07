import { monitorEventLoopDelay, PerformanceObserver } from 'perf_hooks'
import * as v8 from 'v8'

import { Injectable, Logger, OnModuleDestroy } from '@nestjs/common'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { InjectDataSource } from '@nestjs/typeorm'
import { DataSource } from 'typeorm'
import Redis from 'ioredis'

// Redis INFO 扁平解析（同 mon_dashboard.service，避免引入 redis-info 依赖）
const parseRedisInfo = (text: string): Record<string, string> => {
  const result: Record<string, string> = {}
  for (const line of text.split('\n')) {
    const trimmed = line.trim()
    if (!trimmed || trimmed.startsWith('#')) continue
    const idx = trimmed.indexOf(':')
    if (idx === -1) continue
    result[trimmed.slice(0, idx)] = trimmed.slice(idx + 1)
  }
  return result
}

// 系统级进程指标
export interface SystemProcessMetrics {
  memory: { rss: number; heapUsed: number; heapTotal: number; external: number; arrayBuffers: number; heapSizeLimit: number }
  cpu: { percent: number }
  uptime: number
  handles: number
  eventLoop: { mean: number; p50: number; p99: number; max: number }
  mysqlPools: Record<string, { total: number; free: number; queued: number; limit: number }>
  mysqlServer: { threadsConnected: number; threadsRunning: number; slowQueries: number; questions: number; abortedConnects: number; abortedClients: number; innodbRowLockWaits: number; innodbRowLockTimeAvg: number; bufferPoolHitRate: number; tmpDiskTableRate: number }
  redis: { connectedClients: number; usedMemory: number; usedMemoryPeak: number; opsPerSec: number; blockedClients: number; rejectedConnections: number; keyspaceHits: number; keyspaceMisses: number; fragmentationRatio: number }
  gc: { majorCount: number; minorCount: number; lastPauseMs: number; maxPauseMs: number; totalPauseMs: number }
}

@Injectable()
export class MonProcessMetricsService implements OnModuleDestroy {
  private readonly logger = new Logger(MonProcessMetricsService.name)

  constructor(
    @InjectRedis() private readonly redis: Redis,
    @InjectDataSource() private readonly dataSource: DataSource,
  ) {
    this.eventLoopMonitor = monitorEventLoopDelay({ resolution: 20 })
    this.eventLoopMonitor.enable()

    try {
      this.gcObserver = new PerformanceObserver((list) => {
        for (const entry of list.getEntries()) {
          const pause = entry.duration
          const kind = (entry as any).detail?.kind
          // kind: 1=Scavenge(Minor), 2=MarkSweepCompact(Major), 4=IncrementalMarking, 8=ProcessWeakCallbacks
          if (kind === 2 || kind === 4) this.gcStats.majorCount++
          else this.gcStats.minorCount++
          this.gcStats.lastPauseMs = Math.round(pause * 100) / 100
          if (pause > this.gcStats.maxPauseMs) this.gcStats.maxPauseMs = Math.round(pause * 100) / 100
          this.gcStats.totalPauseMs = Math.round((this.gcStats.totalPauseMs + pause) * 100) / 100
        }
      })
      this.gcObserver.observe({ entryTypes: ['gc'] })
    } catch (e) { this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)) }
  }

  private eventLoopMonitor: ReturnType<typeof monitorEventLoopDelay>
  private gcStats = { majorCount: 0, minorCount: 0, lastPauseMs: 0, maxPauseMs: 0, totalPauseMs: 0 }
  private gcObserver: PerformanceObserver | null = null
  private lastCpuUsage = process.cpuUsage()
  private lastCpuTime = Date.now()
  private metricsCache: SystemProcessMetrics | null = null
  private metricsCacheAt = 0
  // 事件循环滚动窗口：窗口长度对齐最慢消费者（trend sampler / worker 心跳皆 10s）
  private readonly EL_WINDOW_MS = 10_000
  private elWindowStartAt = Date.now()
  private elWindowSnapshot: SystemProcessMetrics['eventLoop'] | null = null
  private mysqlServerCache: SystemProcessMetrics['mysqlServer'] | null = null
  private mysqlServerCacheAt = 0
  private redisCache: SystemProcessMetrics['redis'] | null = null
  private redisCacheAt = 0

  async getMetrics(): Promise<SystemProcessMetrics> {
    const now = Date.now()
    if (this.metricsCache && now - this.metricsCacheAt < 2000) return this.metricsCache

    const mem = process.memoryUsage()
    const heap = v8.getHeapStatistics()

    // CPU 增量计算
    const cpuRaw = process.cpuUsage(this.lastCpuUsage)
    const elapsed = Math.max(1, now - this.lastCpuTime)
    const cpuPercent = Math.round((cpuRaw.user + cpuRaw.system) / 1000 / elapsed * 100) / 100
    this.lastCpuUsage = process.cpuUsage()
    this.lastCpuTime = now

    // 事件循环：定长滚动窗口（EL_WINDOW_MS），读取方一律不 reset
    // [人工决策-2026-08-06 22:48:00] 这里有两个都不能要的极端，取中间解：
    //  ① 原实现「读完就 reset」——本方法有 4 个调用方且周期不同（dashboard 5s、mon_trend_sampler 10s、
    //     mon_worker_registry 心跳 10s、diag report 按需），谁先调谁清零，其余调用方拿到残缺窗口，
    //     同一时刻 diag 页与 dashboard 的 p99 取决于调用相位，互不可比也不可复现。
    //  ② 「干脆不 reset」——直方图变成「进程启动以来累计分布」，一次历史尖峰永久污染后续所有读数：
    //     前端 dashboard.vue 的 max>200ms、p99>50ms 阈值会一直标红，系统早恢复了图表仍偏高；
    //     mon_trend_sampler 每 10s 把 p99/max 采进趋势历史，尖峰会被抹平成一条持续高位的直线。
    // 取中间解：由本方法按固定窗口统一 reset（单一所有者），窗口内的多次读取共享同一份快照口径，
    // 跨窗口则滚动前进，指标始终反映「最近 EL_WINDOW_MS 内」的真实分布。
    // 窗口取 10s 对齐最慢消费者（trend sampler / worker 心跳），保证它们每次采到的都是新窗口而非空窗。
    const el = this.eventLoopMonitor
    if (now - this.elWindowStartAt >= this.EL_WINDOW_MS) {
      this.elWindowSnapshot = {
        mean: Math.round(el.mean / 1e6),
        p50: Math.round(el.percentile(50) / 1e6),
        p99: Math.round(el.percentile(99) / 1e6),
        max: Math.round(el.max / 1e6),
      }
      el.reset()
      this.elWindowStartAt = now
    }
    // 窗口尚未走完（进程刚起、还没攒够一个窗口）时快照为空，退回读当前累积值，避免首屏显示全 0
    const eventLoop = this.elWindowSnapshot ?? {
      mean: Math.round(el.mean / 1e6),
      p50: Math.round(el.percentile(50) / 1e6),
      p99: Math.round(el.percentile(99) / 1e6),
      max: Math.round(el.max / 1e6),
    }

    // 单 DataSource，连接池只有 default 一个
    const mysqlPools = {
      default: this._getPoolStats(this.dataSource),
    }
    const [mysqlServer, redisStats] = await Promise.all([
      this.getMysqlServerStats(),
      this.getRedisStats(),
    ])

    // Node.js 内部 API，无公开替代方案，降级返回 -1
    let handles = -1
    try { handles = (process as NodeJS.Process & { _getActiveHandles: () => unknown[] })._getActiveHandles().length } catch (e) { this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)) }

    const result: SystemProcessMetrics = {
      memory: { rss: mem.rss, heapUsed: mem.heapUsed, heapTotal: mem.heapTotal, external: mem.external, arrayBuffers: mem.arrayBuffers, heapSizeLimit: heap.heap_size_limit },
      cpu: { percent: cpuPercent },
      uptime: Math.round(process.uptime()),
      handles,
      eventLoop,
      mysqlPools,
      mysqlServer,
      redis: redisStats,
      gc: { ...this.gcStats },
    }
    this.metricsCache = result
    this.metricsCacheAt = now
    return result
  }

  // ========== MySQL 连接池 ==========

  private _getPoolStats(ds: DataSource): { total: number; free: number; queued: number; limit: number } {
    try {
      const pool = (ds.driver as any).pool
      if (!pool) return { total: 0, free: 0, queued: 0, limit: 0 }
      return {
        total: pool._allConnections?.length ?? 0,
        free: pool._freeConnections?.length ?? 0,
        queued: pool._connectionQueue?.length ?? 0,
        limit: pool.config?.connectionLimit ?? 0,
      }
    } catch (e) { this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)); return { total: 0, free: 0, queued: 0, limit: 0 } }
  }

  // ========== MySQL 服务端状态（3 秒缓存）==========

  private async getMysqlServerStats(): Promise<SystemProcessMetrics['mysqlServer']> {
    const now = Date.now()
    if (this.mysqlServerCache && now - this.mysqlServerCacheAt < 3000) return this.mysqlServerCache
    const empty: SystemProcessMetrics['mysqlServer'] = { threadsConnected: 0, threadsRunning: 0, slowQueries: 0, questions: 0, abortedConnects: 0, abortedClients: 0, innodbRowLockWaits: 0, innodbRowLockTimeAvg: 0, bufferPoolHitRate: 0, tmpDiskTableRate: 0 }
    try {
      const rows: Array<{ Variable_name: string; Value: string }> = await this.dataSource.query(
        `SHOW STATUS WHERE Variable_name IN ('Threads_connected','Threads_running','Slow_queries','Questions','Aborted_connects','Aborted_clients','Innodb_row_lock_current_waits','Innodb_row_lock_time_avg','Innodb_buffer_pool_read_requests','Innodb_buffer_pool_reads','Created_tmp_disk_tables','Created_tmp_tables')`,
      )
      const m = new Map(rows.map((r) => [r.Variable_name, Number(r.Value) || 0]))
      const bpReqs = m.get('Innodb_buffer_pool_read_requests') ?? 0
      const bpReads = m.get('Innodb_buffer_pool_reads') ?? 0
      const tmpDisk = m.get('Created_tmp_disk_tables') ?? 0
      const tmpAll = m.get('Created_tmp_tables') ?? 0
      this.mysqlServerCache = {
        threadsConnected: m.get('Threads_connected') ?? 0,
        threadsRunning: m.get('Threads_running') ?? 0,
        slowQueries: m.get('Slow_queries') ?? 0,
        questions: m.get('Questions') ?? 0,
        abortedConnects: m.get('Aborted_connects') ?? 0,
        abortedClients: m.get('Aborted_clients') ?? 0,
        innodbRowLockWaits: m.get('Innodb_row_lock_current_waits') ?? 0,
        innodbRowLockTimeAvg: m.get('Innodb_row_lock_time_avg') ?? 0,
        bufferPoolHitRate: bpReqs > 0 ? Math.round((bpReqs - bpReads) / bpReqs * 10000) / 100 : 0,
        tmpDiskTableRate: tmpAll > 0 ? Math.round(tmpDisk / tmpAll * 10000) / 100 : 0,
      }
      this.mysqlServerCacheAt = now
    } catch (e) {
      this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
      if (!this.mysqlServerCache) this.mysqlServerCache = empty
    }
    return this.mysqlServerCache
  }

  // ========== Redis 状态（3 秒缓存）==========

  private async getRedisStats(): Promise<SystemProcessMetrics['redis']> {
    const now = Date.now()
    if (this.redisCache && now - this.redisCacheAt < 3000) return this.redisCache
    const empty: SystemProcessMetrics['redis'] = { connectedClients: 0, usedMemory: 0, usedMemoryPeak: 0, opsPerSec: 0, blockedClients: 0, rejectedConnections: 0, keyspaceHits: 0, keyspaceMisses: 0, fragmentationRatio: 0 }
    try {
      const info = await this.redis.info()
      const r = parseRedisInfo(info)
      this.redisCache = {
        connectedClients: Number(r.connected_clients) || 0,
        usedMemory: Number(r.used_memory) || 0,
        usedMemoryPeak: Number(r.used_memory_peak) || 0,
        opsPerSec: Number(r.instantaneous_ops_per_sec) || 0,
        blockedClients: Number(r.blocked_clients) || 0,
        rejectedConnections: Number(r.rejected_connections) || 0,
        keyspaceHits: Number(r.keyspace_hits) || 0,
        keyspaceMisses: Number(r.keyspace_misses) || 0,
        fragmentationRatio: Number(r.mem_fragmentation_ratio) || 0,
      }
      this.redisCacheAt = now
    } catch (e) {
      this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
      if (!this.redisCache) this.redisCache = empty
    }
    return this.redisCache
  }

  onModuleDestroy(): void {
    this.eventLoopMonitor.disable()
    this.gcObserver?.disconnect()
  }
}
