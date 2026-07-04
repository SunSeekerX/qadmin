import { Injectable, Logger } from '@nestjs/common'
import { Interval } from '@nestjs/schedule'
import { InjectRedis } from '@nestjs-modules/ioredis'
import Redis from 'ioredis'

import { WORKER_ID } from 'src/common/worker'
import { WorkerKeys, WorkerTTL } from 'src/modules/sys_redis_keys'
import { MonProcessMetricsService } from './mon_dashboard_process.service'

// ========== 数据结构 ==========

export interface EventLoopSample { timestamp: number; mean: number; p50: number; p99: number; max: number }
export interface MemorySample { timestamp: number; rss: number; heapUsed: number; heapTotal: number }
export interface MysqlPoolSample { timestamp: number; total: number; free: number; queued: number }

export interface TrendsData {
  eventLoop: EventLoopSample[]
  memory: MemorySample[]
  mysqlPool: MysqlPoolSample[]
}

const MAX_SAMPLES = 180 // 30 分钟 x 每 10 秒 = 180 个点
const SAMPLE_INTERVAL = 10_000
const SNAPSHOT_EVERY = 3 // 每 3 次采样 (30s) 写一次 Redis 快照

@Injectable()
export class MonTrendSamplerService {
  private readonly logger = new Logger(MonTrendSamplerService.name)
  private eventLoopHistory: EventLoopSample[] = []
  private memoryHistory: MemorySample[] = []
  private mysqlPoolHistory: MysqlPoolSample[] = []
  private sampleCount = 0

  constructor(
    private readonly processMetrics: MonProcessMetricsService,
    @InjectRedis() private readonly redis: Redis,
  ) {}

  @Interval(SAMPLE_INTERVAL)
  async sample(): Promise<void> {
    const m = await this.processMetrics.getMetrics()
    const now = Date.now()

    this.eventLoopHistory.push({ timestamp: now, mean: m.eventLoop.mean, p50: m.eventLoop.p50, p99: m.eventLoop.p99, max: m.eventLoop.max })
    this.memoryHistory.push({ timestamp: now, rss: m.memory.rss, heapUsed: m.memory.heapUsed, heapTotal: m.memory.heapTotal })

    const poolEntries = Object.entries(m.mysqlPools)
    const total = poolEntries.reduce((s, [, p]) => s + p.total, 0)
    const free = poolEntries.reduce((s, [, p]) => s + p.free, 0)
    const queued = poolEntries.reduce((s, [, p]) => s + p.queued, 0)
    this.mysqlPoolHistory.push({ timestamp: now, total, free, queued })

    if (this.eventLoopHistory.length > MAX_SAMPLES) this.eventLoopHistory.shift()
    if (this.memoryHistory.length > MAX_SAMPLES) this.memoryHistory.shift()
    if (this.mysqlPoolHistory.length > MAX_SAMPLES) this.mysqlPoolHistory.shift()

    if (++this.sampleCount % SNAPSHOT_EVERY === 0) {
      this.redis.set(WorkerKeys.snapshot(WORKER_ID, 'trends'), JSON.stringify(this.getTrends()), 'EX', WorkerTTL.SNAPSHOT_SEC)
        .catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }
  }

  getTrends(): TrendsData {
    return {
      eventLoop: this.eventLoopHistory,
      memory: this.memoryHistory,
      mysqlPool: this.mysqlPoolHistory,
    }
  }

  async getAllWorkerTrends(workerIds: string[]): Promise<Record<string, TrendsData>> {
    if (workerIds.length === 0) return {}
    const p = this.redis.pipeline()
    for (const wid of workerIds) p.get(WorkerKeys.snapshot(wid, 'trends'))
    const results = await p.exec()
    const trends: Record<string, TrendsData> = {}
    for (let i = 0; i < workerIds.length; i++) {
      const json = results[i]?.[1] as string | null
      if (json) {
        try { trends[workerIds[i]] = JSON.parse(json) } catch (e) { this.logger.warn(`worker 趋势快照 JSON 损坏 ${workerIds[i]}: ${e instanceof Error ? (e.stack || e.message) : String(e)}`) }
      }
    }
    return trends
  }
}
