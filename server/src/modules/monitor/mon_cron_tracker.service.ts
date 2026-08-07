import { Injectable, Logger, BadRequestException, OnApplicationBootstrap, OnModuleDestroy } from '@nestjs/common'
import { InjectRedis } from '@nestjs-modules/ioredis'
import Redis from 'ioredis'
import { CronExpressionParser } from 'cron-parser'

import { DateTime, luxonFrom } from 'src/common/libs'
import { env } from 'src/common/env'
import { ClickHouseService } from 'src/shared/clickhouse.service'
import { DistributedLockService } from 'src/shared/distributed_lock.service'
import { CronTrackerKeys } from 'src/modules/sys_redis_keys'

interface CronLogRow {
  task_name: string
  task_group: string
  started_at: string
  finished_at: string | null
  duration_ms: number
  success: number
  error_message: string | null
  details_json: string | null
}

export interface CronLogRecord {
  taskName: string
  taskGroup: string
  startedAt: string
  finishedAt: string | null
  durationMs: number
  success: number
  errorMessage: string | null
  detailsJson: string | null
}

const toCronLogRecord = (row: CronLogRow): CronLogRecord => ({
  taskName: row.task_name,
  taskGroup: row.task_group,
  startedAt: row.started_at,
  finishedAt: row.finished_at,
  durationMs: Number(row.duration_ms),
  success: Number(row.success),
  errorMessage: row.error_message,
  detailsJson: row.details_json,
})

interface TaskMeta {
  group: string
  description: string
  cronExpr: string
  triggerFn?: () => Promise<any>
}

interface LastRun {
  at: string
  durationMs: number
  success: boolean
  error?: string
}

export interface CronTaskInfo {
  name: string
  group: string
  description: string
  cronExpr: string
  memoryOnly: boolean
  running: boolean
  enabled: boolean
  triggerable: boolean
  nextRunAt: string | null
  consecutiveFailures: number
  lastRun: LastRun | null
}

const isHighFrequency = (cronExpr: string): boolean => {
  if (cronExpr.startsWith('@Interval')) return true
  const parts = cronExpr.split(/\s+/)
  if (parts.length === 6 && parts[0] !== '0') return true
  return false
}

const CRON_EXPRESSION_MAP: Record<string, string> = {
  EVERY_SECOND: '* * * * *',
  EVERY_5_SECONDS: '* * * * *',
  EVERY_10_SECONDS: '* * * * *',
  EVERY_30_SECONDS: '* * * * *',
  EVERY_MINUTE: '* * * * *',
  EVERY_5_MINUTES: '*/5 * * * *',
  EVERY_10_MINUTES: '*/10 * * * *',
  EVERY_30_MINUTES: '*/30 * * * *',
  EVERY_HOUR: '0 * * * *',
}

const computeNextRun = (cronExpr: string): string | null => {
  if (cronExpr.startsWith('@Interval') || cronExpr === 'TTL') return null
  try {
    let expr = CRON_EXPRESSION_MAP[cronExpr]
    if (!expr) {
      const parts = cronExpr.split(/\s+/)
      expr = parts.length === 6 ? parts.slice(1).join(' ') : cronExpr
    }
    return CronExpressionParser.parse(expr, { tz: env.bizTimezone }).next().toISOString()
  } catch (e) {
    trackerLog.error(e instanceof Error ? (e.stack || e.message) : String(e))
    return null
  }
}

const CH_TABLE = 'qadmin_cron_log'
const trackerLog = new Logger('MonCronTrackerService')

@Injectable()
export class MonCronTrackerService implements OnApplicationBootstrap, OnModuleDestroy {
  private readonly logger = trackerLog
  private readonly registry = new Map<string, TaskMeta>()
  private readonly runningTasks = new Set<string>()
  private readonly pendingClickhouseWrites = new Set<Promise<void>>()
  private startupAt = 0
  private readonly WARMUP_MS = 20_000
  private warmupLogged = false
  private readonly warmupTasks = new Set<string>()

  constructor(
    private readonly clickhouse: ClickHouseService,
    private readonly lockService: DistributedLockService,
    @InjectRedis() private readonly redis: Redis,
  ) {
    this.register('tracker.cleanOldLogs', {
      group: 'admin', description: 'Cron 日志清理 (ClickHouse TTL 自动, 7天)', cronExpr: 'TTL',
    })
  }

  register(name: string, meta: TaskMeta): void {
    this.registry.set(name, meta)
  }

  async toggle(name: string): Promise<boolean> {
    if (!this.registry.has(name)) throw new BadRequestException(`任务 ${name} 不存在`)
    const isMember = await this.redis.sismember(CronTrackerKeys.disabled, name)
    if (isMember) {
      await this.redis.srem(CronTrackerKeys.disabled, name)
      return true
    }
    await this.redis.sadd(CronTrackerKeys.disabled, name)
    return false
  }

  async isDisabled(name: string): Promise<boolean> {
    const disabled = await this.redis.sismember(CronTrackerKeys.disabled, name)
    if (disabled) return true
    if (this.isInWarmup(name)) return true
    return false
  }

  onApplicationBootstrap(): void {
    this.markReady()
  }

  async onModuleDestroy(): Promise<void> {
    await this.flushPendingClickhouseWrites()
  }

  markReady(): void {
    this.startupAt = Date.now()
    this.logger.log(`应用就绪，启动预热期 ${this.WARMUP_MS / 1000}s`)
  }

  private isInWarmup(name: string): boolean {
    if (!this.warmupTasks.has(name)) return false
    if (!this.startupAt) return true
    const elapsed = Date.now() - this.startupAt
    if (elapsed >= this.WARMUP_MS) {
      if (!this.warmupLogged) {
        this.warmupLogged = true
        this.logger.log(`启动预热期结束 (${this.WARMUP_MS / 1000}s)，DB 任务开始执行`)
      }
      return false
    }
    return true
  }

  async trigger(name: string): Promise<void> {
    const meta = this.registry.get(name)
    if (!meta) throw new BadRequestException(`任务 ${name} 不存在`)
    if (!meta.triggerFn) throw new BadRequestException(`任务 ${name} 不支持手动触发`)
    if (this.runningTasks.has(name)) throw new BadRequestException(`任务 ${name} 正在运行中`)
    const disabled = await this.redis.sismember(CronTrackerKeys.disabled, name)
    if (disabled) throw new BadRequestException(`任务 ${name} 已禁用`)
    await this.track(name, meta.triggerFn, undefined, true)
  }

  report(name: string, success: boolean, durationMs: number, error?: string, details?: Record<string, any>): void {
    this.redis.sismember(CronTrackerKeys.disabled, name).then(disabled => {
      if (disabled) return
      this._doReport(name, success, durationMs, error, details)
    }).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
  }

  private _doReport(name: string, success: boolean, durationMs: number, error?: string, details?: Record<string, any>): void {
    const meta = this.registry.get(name)
    const lastRun: LastRun = { at: new Date().toISOString(), durationMs, success, error }
    this.redis.hset(CronTrackerKeys.lastRuns, name, JSON.stringify(lastRun)).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    if (success) {
      this.redis.hset(CronTrackerKeys.failures, name, '0').catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    } else {
      this.redis.hincrby(CronTrackerKeys.failures, name, 1).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }
    if (meta && !isHighFrequency(meta.cronExpr)) {
      const now = DateTime.now()
      this.trackClickhouseWrite(this.clickhouse.insert(CH_TABLE, [{
        task_name: name,
        task_group: meta.group,
        started_at: now.minus({ milliseconds: durationMs }).toFormat('yyyy-MM-dd HH:mm:ss'),
        finished_at: now.toFormat('yyyy-MM-dd HH:mm:ss'),
        duration_ms: durationMs,
        success: success ? 1 : 0,
        error_message: error?.slice(0, 2000) ?? null,
        details_json: details ? JSON.stringify(details) : null,
      }]).catch((e) => this.logger.warn(e instanceof Error ? `cron log 写入失败: ${e.message}\n${e.stack || e.message}` : String(e))))
    }
  }

  async track<T>(name: string, fn: () => Promise<T>, details?: Record<string, any>, force = false): Promise<T> {
    const disabled = force
      ? !!(await this.redis.sismember(CronTrackerKeys.disabled, name))
      : await this.isDisabled(name)
    if (disabled) {
      this.logger.debug(`任务 ${name} 跳过 (disabled/warmup)`)
      return undefined as T
    }
    const meta = this.registry.get(name)
    const startedAt = new Date()
    this.runningTasks.add(name)
    try {
      const result = await fn()
      const durationMs = Date.now() - startedAt.getTime()
      const lastRun: LastRun = { at: startedAt.toISOString(), durationMs, success: true }
      await this.redis.hset(CronTrackerKeys.lastRuns, name, JSON.stringify(lastRun))
      this.runningTasks.delete(name)
      await this.redis.hset(CronTrackerKeys.failures, name, '0')
      if (meta && !isHighFrequency(meta.cronExpr)) {
        this.trackClickhouseWrite(this.clickhouse.insert(CH_TABLE, [{
          task_name: name,
          task_group: meta?.group ?? 'unknown',
          started_at: luxonFrom(startedAt).toFormat('yyyy-MM-dd HH:mm:ss'),
          finished_at: DateTime.now().toFormat('yyyy-MM-dd HH:mm:ss'),
          duration_ms: durationMs,
          success: 1,
          error_message: null,
          details_json: details ? JSON.stringify(details) : null,
        }]).catch((e) => this.logger.warn(e instanceof Error ? `cron log 写入失败: ${e.message}\n${e.stack || e.message}` : String(e))))
      }
      return result
    } catch (e) {
      this.logger.error(e instanceof Error ? (e.stack || e.message) : String(e))
      const durationMs = Date.now() - startedAt.getTime()
      const lastRun: LastRun = { at: startedAt.toISOString(), durationMs, success: false, error: e.message }
      await this.redis.hset(CronTrackerKeys.lastRuns, name, JSON.stringify(lastRun))
      this.runningTasks.delete(name)
      await this.redis.hincrby(CronTrackerKeys.failures, name, 1)
      if (meta && !isHighFrequency(meta.cronExpr)) {
        this.trackClickhouseWrite(this.clickhouse.insert(CH_TABLE, [{
          task_name: name,
          task_group: meta?.group ?? 'unknown',
          started_at: luxonFrom(startedAt).toFormat('yyyy-MM-dd HH:mm:ss'),
          finished_at: DateTime.now().toFormat('yyyy-MM-dd HH:mm:ss'),
          duration_ms: durationMs,
          success: 0,
          error_message: e.message?.slice(0, 2000) ?? null,
          details_json: details ? JSON.stringify(details) : null,
        }]).catch((err) => this.logger.warn(err instanceof Error ? `cron log 写入失败: ${err.message}\n${err.stack || err.message}` : String(err))))
      }
      throw e
    }
  }

  private trackClickhouseWrite(promise: Promise<void>): void {
    this.pendingClickhouseWrites.add(promise)
    promise.finally(() => this.pendingClickhouseWrites.delete(promise)).catch(() => {})
  }

  private async flushPendingClickhouseWrites(): Promise<void> {
    while (this.pendingClickhouseWrites.size > 0) {
      await Promise.allSettled([...this.pendingClickhouseWrites])
    }
  }

  // fn 可选接 lock 自查持锁状态 [人工决策-2026-08-05 12:18:44]：withLock 的续租在「Lua 明确返 0」时只置
  // lost 标记并停续租，无法中断已在执行的回调——「锁真丢了就停手」必须由 fn 自己落实，否则本 worker 把副作用
  // 做完、另一端已拿新锁在跑同一任务，造成跨端重复执行（本项目多后端共库抢同一把 cron 锁，风险更高）。
  // 约束：带循环且单步副作用非幂等（累加型 UPDATE、发消息、下发远程命令、扣费）的 fn 必须在每次副作用前查
  // lock.isHeld()；幂等 fn 可忽略该参数。判例见 modules_biz/proxy_pool/proxy_pool.service.ts flushMysqlDelta
  async trackWithLock<T>(name: string, fn: (lock?: { isHeld: () => boolean }) => Promise<T>, ttlMs = 30_000, details?: Record<string, any>): Promise<T | undefined> {
    const lockKey = CronTrackerKeys.lock(name)
    const result = await this.lockService.withLock(lockKey, (lock) => this.track(name, () => fn(lock), details), ttlMs)
    if (result === null) {
      this.logger.debug(`任务 ${name} 跳过 (分布式锁被占用)`)
      return undefined
    }
    return result
  }

  async getTaskList(): Promise<CronTaskInfo[]> {
    const [lastRunsRaw, disabledSet, failuresRaw] = await Promise.all([
      this.redis.hgetall(CronTrackerKeys.lastRuns),
      this.redis.smembers(CronTrackerKeys.disabled),
      this.redis.hgetall(CronTrackerKeys.failures),
    ])
    const disabledNames = new Set(disabledSet)
    const list: CronTaskInfo[] = []
    for (const [name, meta] of this.registry) {
      const lastRunJson = lastRunsRaw[name]
      const lastRun: LastRun | null = lastRunJson ? JSON.parse(lastRunJson) : null
      list.push({
        name,
        group: meta.group,
        description: meta.description,
        cronExpr: meta.cronExpr,
        memoryOnly: isHighFrequency(meta.cronExpr),
        running: this.runningTasks.has(name),
        enabled: !disabledNames.has(name),
        triggerable: !!meta.triggerFn,
        nextRunAt: computeNextRun(meta.cronExpr),
        consecutiveFailures: Number(failuresRaw[name] ?? 0),
        lastRun,
      })
    }
    return list.sort((a, b) => a.group.localeCompare(b.group) || a.name.localeCompare(b.name))
  }

  async getTaskHistory(name: string, limit = 50): Promise<CronLogRecord[]> {
    const rows = await this.clickhouse.query<CronLogRow>(
      `SELECT * FROM ${CH_TABLE} WHERE task_name = {name:String} ORDER BY started_at DESC LIMIT {limit:UInt32}`,
      { name, limit },
    )
    return rows.map(toCronLogRecord)
  }

  async getAllHistory(limit = 100): Promise<CronLogRecord[]> {
    const rows = await this.clickhouse.query<CronLogRow>(
      `SELECT * FROM ${CH_TABLE} ORDER BY started_at DESC LIMIT {limit:UInt32}`,
      { limit },
    )
    return rows.map(toCronLogRecord)
  }

  async getAggregateStats(): Promise<CronAggregateItem[]> {
    const rows = await this.clickhouse.query<{ task_name: string; task_group: string; duration_ms: number; success: number }>(`
      SELECT task_name, task_group, duration_ms, success FROM (
        SELECT task_name, task_group, duration_ms, success,
          ROW_NUMBER() OVER (PARTITION BY task_name ORDER BY started_at DESC) AS rn
        FROM ${CH_TABLE}
      ) WHERE rn <= 200
    `)
    const grouped = new Map<string, { taskGroup: string; durations: number[]; failCount: number }>()
    for (const r of rows) {
      let entry = grouped.get(r.task_name)
      if (!entry) {
        entry = { taskGroup: r.task_group, durations: [], failCount: 0 }
        grouped.set(r.task_name, entry)
      }
      entry.durations.push(Number(r.duration_ms))
      if (!r.success) entry.failCount++
    }
    const result: CronAggregateItem[] = []
    for (const [taskName, { taskGroup, durations, failCount }] of grouped) {
      durations.sort((a, b) => a - b)
      const count = durations.length
      const sum = durations.reduce((s, d) => s + d, 0)
      const p95Index = Math.ceil(count * 0.95) - 1
      result.push({
        taskName, taskGroup,
        execCount: count,
        avgDurationMs: Math.round(sum / count),
        p95DurationMs: durations[p95Index] ?? 0,
        maxDurationMs: durations[count - 1] ?? 0,
        minDurationMs: durations[0] ?? 0,
        failCount,
        failRate: count > 0 ? Math.round(failCount / count * 10000) / 100 : 0,
      })
    }
    return result.sort((a, b) => b.avgDurationMs - a.avgDurationMs)
  }

  async exportData(limit = 50): Promise<CronExportData> {
    const [taskList, aggregate, recentHistory] = await Promise.all([
      this.getTaskList(),
      this.getAggregateStats(),
      this.getAllHistory(limit),
    ])
    return { aggregate, recentHistory, taskList, exportedAt: new Date().toISOString() }
  }
}

export interface CronAggregateItem {
  taskName: string
  taskGroup: string
  execCount: number
  avgDurationMs: number
  p95DurationMs: number
  maxDurationMs: number
  minDurationMs: number
  failCount: number
  failRate: number
}

export interface CronExportData {
  aggregate: CronAggregateItem[]
  recentHistory: CronLogRecord[]
  taskList: CronTaskInfo[]
  exportedAt: string
}
