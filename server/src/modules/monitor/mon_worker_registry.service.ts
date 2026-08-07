import { Injectable, Logger, OnModuleInit, OnModuleDestroy } from '@nestjs/common'
import { InjectRedis } from '@nestjs-modules/ioredis'
import Redis from 'ioredis'

import { WORKER_ID, WORKER_LANG, WORKER_HOSTNAME } from 'src/common/worker'
import { WorkerKeys, WorkerTTL } from 'src/modules/sys_redis_keys'
import { MonProcessMetricsService } from './mon_dashboard_process.service'

// 跨语言 worker 注册表（与 Go/Rust 等后端共享 qadmin:workers 契约）
// 本端职责：注册自身 + 10s 心跳续期 + 周期写 process 快照 + 聚合所有 worker 指标
@Injectable()
export class MonWorkerRegistryService implements OnModuleInit, OnModuleDestroy {
  private hbTimer: ReturnType<typeof setInterval>
  private readonly logger = new Logger(MonWorkerRegistryService.name)

  constructor(
    @InjectRedis() private readonly redis: Redis,
    private readonly processMetrics: MonProcessMetricsService,
  ) {}

  async onModuleInit() {
    const startedAt = new Date().toISOString()
    const buildInfo = () => JSON.stringify({ lang: WORKER_LANG, pid: process.pid, hostname: WORKER_HOSTNAME, startedAt, lastHeartbeat: new Date().toISOString() })

    // 首次注册 + 心跳 + 快照（Redis 异常不阻断后端启动，心跳定时器会自愈）
    try {
      await this.redis.hset(WorkerKeys.workers, WORKER_ID, buildInfo())
      await this.redis.set(WorkerKeys.heartbeat(WORKER_ID), '1', 'PX', WorkerTTL.HEARTBEAT_MS)
      await this.writeSnapshot()
    } catch (e) {
      this.logger.warn(`[worker registry] 初始注册失败(定时器将重试): ${e instanceof Error ? (e.stack || e.message) : String(e)}`)
    }

    // 10s 心跳续期：续 heartbeat + 回写 workers 注册项自愈（HSET 幂等）+ 写 process 快照
    this.hbTimer = setInterval(() => {
      this.redis.pipeline()
        .set(WorkerKeys.heartbeat(WORKER_ID), '1', 'PX', WorkerTTL.HEARTBEAT_MS)
        .hset(WorkerKeys.workers, WORKER_ID, buildInfo())
        .exec()
        .catch((e) => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
      this.writeSnapshot().catch((e) => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }, 10_000)
  }

  async onModuleDestroy() {
    clearInterval(this.hbTimer)
    await this.redis.hdel(WorkerKeys.workers, WORKER_ID).catch((e) => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    await this.redis.del(WorkerKeys.heartbeat(WORKER_ID), WorkerKeys.snapshot(WORKER_ID, 'process')).catch((e) => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
  }

  // 写本端 process 快照（供 dashboard 集群视图聚合）
  private async writeSnapshot() {
    const metrics = await this.processMetrics.getMetrics()
    await this.redis.set(WorkerKeys.snapshot(WORKER_ID, 'process'), JSON.stringify(metrics), 'EX', WorkerTTL.SNAPSHOT_SEC)
  }

  // ========== 只读查询 ==========

  // 在线 worker id 列表（心跳存在判定 + 惰性清理过期注册项）
  // registered 可由调用方传入已读到的注册表，省掉一次 hgetall 往返（见 getWorkerList 注释）
  async getOnlineWorkers(registered?: Record<string, string>): Promise<string[]> {
    const all = registered ?? await this.redis.hgetall(WorkerKeys.workers)
    const wids = Object.keys(all)
    if (wids.length === 0) return []
    const p = this.redis.pipeline()
    for (const wid of wids) p.exists(WorkerKeys.heartbeat(wid))
    const res = await p.exec()
    if (!res) return [] // pipeline 失败(Redis 中断)：本次视为无在线 worker，下次重试
    const result: string[] = []
    for (let i = 0; i < wids.length; i++) {
      if (res?.[i]?.[1] === 1) result.push(wids[i])
      else await this.redis.hdel(WorkerKeys.workers, wids[i]).catch((e) => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))) // 惰性清理
    }
    return result
  }

  async getWorkerList(): Promise<Array<{ id: string; lang: string; pid: number; hostname: string; startedAt: string }>> {
    // [人工决策-2026-08-06 22:30:09] 注册表只读一次，复用给 getOnlineWorkers：
    // 原先本方法 hgetall 一次、内部 getOnlineWorkers 又 hgetall 同一个 key 一次，同一请求白跑一半往返。
    // dashboard 3 秒轮询 × 多后端共库，这类重复往返按后端数放大（见全局规则「循环内 I/O 批量化」的同源动机）。
    const all = await this.redis.hgetall(WorkerKeys.workers)
    const onlineSet = new Set(await this.getOnlineWorkers(all))
    return Object.entries(all)
      .filter(([wid]) => onlineSet.has(wid))
      .map(([id, json]) => {
        // Redis 反序列化是系统边界，防损坏/跨语言格式不一致的 JSON
        try {
          const info = JSON.parse(json)
          return { id, lang: info.lang, pid: info.pid, hostname: info.hostname, startedAt: info.startedAt }
        } catch (e) {
          this.logger.warn(`worker 注册项 JSON 损坏 ${id}: ${e instanceof Error ? (e.stack || e.message) : String(e)}`)
          return null
        }
      })
      .filter(Boolean)
  }

  // 聚合所有 worker 的 process 快照 → { workers, metrics, slots }
  async getAllWorkerMetrics() {
    const rawWorkers = await this.getWorkerList()
    if (rawWorkers.length === 0) return { workers: [], metrics: {}, slots: {} }

    const p = this.redis.pipeline()
    for (const w of rawWorkers) p.get(WorkerKeys.snapshot(w.id, 'process'))
    const results = await p.exec()
    if (!results) return { workers: [], metrics: {}, slots: {} } // pipeline 失败：降级空集

    const metrics: Record<string, any> = {}
    const slots: Record<string, { totalConcurrent: number; totalWaiting: number }> = {}
    const workers: Array<any> = []

    for (let i = 0; i < rawWorkers.length; i++) {
      const wid = rawWorkers[i].id
      const processJson = results?.[i]?.[1] as string | null
      // Redis 反序列化边界，防损坏 JSON 拖垮整个聚合
      let parsed = null
      try {
        parsed = processJson ? JSON.parse(processJson) : null
      } catch (e) {
        this.logger.warn(`worker 快照 JSON 损坏 ${wid}: ${e instanceof Error ? (e.stack || e.message) : String(e)}`)
      }
      metrics[wid] = parsed
      workers.push({ ...rawWorkers[i], hasMetrics: !!parsed, hasSlots: false })
      slots[wid] = { totalConcurrent: 0, totalWaiting: 0 }
    }

    return { workers, metrics, slots }
  }
}
