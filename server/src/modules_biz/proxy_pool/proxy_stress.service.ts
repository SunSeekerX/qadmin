import { Injectable, Logger, OnModuleDestroy, BadRequestException, ConflictException } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { Repository } from 'typeorm'
import * as crypto from 'node:crypto'
import { Response } from 'express'
import { InjectRedis } from '@nestjs-modules/ioredis'
import Redis from 'ioredis'

import { attachRedisConnLog } from 'src/common/redis_conn_log'
import * as tenantContext from 'src/common/tenant_context'
import { bizError } from 'src/common/i18n/error_code'
import { ProxyPool } from './proxy.entities'
import { ProxyStressKeys, ProxyStressKeyTTL, ProxyStressKeyLimits } from './proxy_redis_keys'
import { maskProxyUrl } from './shared/proxy_pool_utils'
import {
  LIMITS,
  PRESET_TARGETS,
  type PresetTarget,
  type ProgressCallback,
  type ProgressSnapshot,
  type StressTestMode,
  type StressTestRequest,
  type StressTestResult,
} from './proxy_stress_types'
import {
  runBandwidthMode,
  runCountMode,
  runDurationMode,
  runExploreMode,
  runSocksDiagMode,
  runStepMode,
} from './proxy_stress_runners'

export type { PresetTarget, StressTestRequest }

// Redis key / TTL / limit 从 registry 引用
const { task: STRESS_TASK_KEY, progressChannel: STRESS_PROGRESS_CH, stopChannel: STRESS_STOP_CH, activeCount: STRESS_ACTIVE_COUNT } = ProxyStressKeys
const STRESS_TASK_TTL = ProxyStressKeyTTL.TASK
const MAX_CONCURRENT_TASKS = ProxyStressKeyLimits.MAX_CONCURRENT_TASKS
// 运行期间的续租间隔（秒）
const RENEW_INTERVAL_MS = 60_000
// activeCount 兜底 TTL，覆盖最长可能任务时长
const ACTIVE_COUNT_TTL = 30 * 60

@Injectable()
export class ProxyStressService implements OnModuleDestroy {
  private logger = new Logger('ProxyStress')
  // 本 worker 运行中的任务
  private localTasks = new Map<string, { abort: AbortController; renewTimer: ReturnType<typeof setInterval>; shutdownStopped: boolean }>()
  // 订阅跨 worker stop 信号
  private stopSubRedis: Redis | null = null

  constructor(
    @InjectRepository(ProxyPool) private proxyRepo: Repository<ProxyPool>,
    @InjectRedis() private redis: Redis,
  ) {
    this.subscribeStopChannel()
  }

  async onModuleDestroy() {
    this.stopSubRedis?.disconnect()
    const shutdownError = '服务器正在重启，任务被终止'
    for (const [taskId, task] of this.localTasks) {
      task.shutdownStopped = true
      task.abort.abort()
      clearInterval(task.renewTimer)
      await this.redis.hset(STRESS_TASK_KEY(taskId), { status: 'stopped', error: shutdownError }).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
      await this.redis.expire(STRESS_TASK_KEY(taskId), STRESS_TASK_TTL).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
      await this.redis.publish(STRESS_PROGRESS_CH(taskId), JSON.stringify({ type: 'stopped', data: { error: shutdownError } })).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
      await this.redis.decr(STRESS_ACTIVE_COUNT).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }
    this.localTasks.clear()
  }

  // 订阅 stop 信号：任何 worker 发布 stop:{taskId}，运行该任务的 worker 收到后 abort
  private subscribeStopChannel() {
    this.stopSubRedis = this.redis.duplicate()
    attachRedisConnLog(this.stopSubRedis, 'stressStop')
    this.stopSubRedis.psubscribe(STRESS_STOP_CH('*')).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    this.stopSubRedis.on('pmessage', (_pattern, channel, _message) => {
      const taskId = channel.split(':').pop()!
      const local = this.localTasks.get(taskId)
      if (local) local.abort.abort()
    })
  }

  getPresetTargets(): PresetTarget[] {
    return PRESET_TARGETS
  }

  async listTasks(): Promise<{ taskId: string; status: string; createdAt: number; proxyId: number; mode: string }[]> {
    const tenantId = tenantContext.getRequiredTenantId()
    const indexKey = ProxyStressKeys.tenantTasks(tenantId)
    const taskIds = await this.redis.smembers(indexKey)
    const tasks: { taskId: string; status: string; createdAt: number; proxyId: number; mode: string }[] = []
    if (!taskIds.length) return tasks
    const pipeline = this.redis.pipeline()
    for (const taskId of taskIds) pipeline.hgetall(STRESS_TASK_KEY(taskId))
    const rows = await pipeline.exec()
    for (let i = 0; i < taskIds.length; i++) {
      if (rows[i][0]) throw rows[i][0]
      const data = rows[i][1] as Record<string, string>
      if (data.status !== 'running' || Number(data.tenantId ?? 0) !== tenantId) {
        await this.redis.srem(indexKey, taskIds[i])
        continue
      }
      tasks.push({
        taskId: taskIds[i],
        status: data.status,
        createdAt: Number(data.createdAt) || 0,
        proxyId: Number(data.proxyId) || 0,
        mode: data.mode || '',
      })
    }
    tasks.sort((a, b) => b.createdAt - a.createdAt)
    return tasks
  }

  // ========== 任务管理（Redis 全局状态） ==========

  async startTask(req: StressTestRequest): Promise<{ taskId: string; ticket: string }> {
    this.validateAndClamp(req)
    const tenantId = tenantContext.getRequiredTenantId()
    const where = tenantContext.isEnabled() ? { id: req.proxyId, tenantId } : { id: req.proxyId }
    if (!(await this.proxyRepo.countBy(where))) throw bizError('NOT_FOUND')
    const indexKey = ProxyStressKeys.tenantTasks(tenantId)

    // Redis 原子检查并发限制
    const activeCount = await this.redis.incr(STRESS_ACTIVE_COUNT)
    if (activeCount > MAX_CONCURRENT_TASKS) {
      await this.redis.decr(STRESS_ACTIVE_COUNT)
      throw new ConflictException(`最多同时运行 ${MAX_CONCURRENT_TASKS} 个压测任务`)
    }
    await this.redis.expire(STRESS_ACTIVE_COUNT, ACTIVE_COUNT_TTL)

    const taskId = crypto.randomBytes(16).toString('hex')
    const ticket = crypto.randomBytes(16).toString('hex')
    const abort = new AbortController()

    // 运行期间定时续租 Redis key TTL
    const renewTimer = setInterval(() => {
      this.redis.expire(STRESS_TASK_KEY(taskId), STRESS_TASK_TTL).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
      this.redis.expire(indexKey, STRESS_TASK_TTL).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
      this.redis.expire(STRESS_ACTIVE_COUNT, ACTIVE_COUNT_TTL).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }, RENEW_INTERVAL_MS)

    this.localTasks.set(taskId, { abort, renewTimer, shutdownStopped: false })

    await this.redis.hset(STRESS_TASK_KEY(taskId), { status: 'running', ticket, tenantId: String(tenantId), createdAt: String(Date.now()), proxyId: String(req.proxyId), mode: req.mode })
    await this.redis.expire(STRESS_TASK_KEY(taskId), STRESS_TASK_TTL)
    await this.redis.sadd(indexKey, taskId)
    await this.redis.expire(indexKey, STRESS_TASK_TTL)

    const onProgress: ProgressCallback = (snap) => {
      this.redis.publish(STRESS_PROGRESS_CH(taskId), JSON.stringify(snap)).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }

    const cleanup = () => {
      clearInterval(renewTimer)
      this.localTasks.delete(taskId)
    }

    this.runStressTest(req, abort.signal, onProgress, tenantId).then(async (result) => {
      if (this.localTasks.get(taskId)?.shutdownStopped) { cleanup(); return }
      const status = abort.signal.aborted ? 'stopped' : 'done'
      await this.redis.hset(STRESS_TASK_KEY(taskId), { status, result: JSON.stringify(result) })
      await this.redis.expire(STRESS_TASK_KEY(taskId), STRESS_TASK_TTL)
      await this.redis.publish(STRESS_PROGRESS_CH(taskId), JSON.stringify({ type: status, data: result }))
      await this.redis.srem(indexKey, taskId)
      cleanup()
      await this.redis.decr(STRESS_ACTIVE_COUNT).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }).catch(async (err) => {
      if (this.localTasks.get(taskId)?.shutdownStopped) { cleanup(); return }
      this.logger.error(err instanceof Error ? (err.stack || err.message) : String(err))
      await this.redis.hset(STRESS_TASK_KEY(taskId), { status: 'error', error: err.message })
      await this.redis.expire(STRESS_TASK_KEY(taskId), STRESS_TASK_TTL)
      await this.redis.publish(STRESS_PROGRESS_CH(taskId), JSON.stringify({ type: 'error', data: { error: err.message } }))
      await this.redis.srem(indexKey, taskId)
      cleanup()
      await this.redis.decr(STRESS_ACTIVE_COUNT).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    })

    return { taskId, ticket }
  }

  async stopTask(taskId: string): Promise<string | null> {
    const task = await this.redis.hgetall(STRESS_TASK_KEY(taskId))
    if (!task.status || Number(task.tenantId ?? 0) !== tenantContext.getRequiredTenantId()) throw bizError('NOT_FOUND')
    const local = this.localTasks.get(taskId)
    if (local) {
      local.abort.abort()
      return null
    }
    if (task.status !== 'running') return null
    await this.redis.publish(STRESS_STOP_CH(taskId), 'stop')
    return null
  }

  // SSE 流式推送（任何 worker 都能 serve）
  async streamSSE(taskId: string, ticket: string, res: Response): Promise<void> {
    const taskData = await this.redis.hgetall(STRESS_TASK_KEY(taskId))
    if (!taskData.status) {
      res.status(404).json({ error: '任务不存在' })
      return
    }
    if (!ticket || ticket !== taskData.ticket) {
      res.status(403).json({ error: 'ticket 无效' })
      return
    }

    res.setHeader('Content-Type', 'text/event-stream')
    res.setHeader('Cache-Control', 'no-cache')
    res.setHeader('Connection', 'keep-alive')
    res.setHeader('X-Accel-Buffering', 'no')

    const terminalStatuses = ['done', 'error', 'stopped']
    let closed = false
    const writeSSE = (snap: ProgressSnapshot) => {
      if (closed) return
      try { res.write(`data: ${JSON.stringify(snap)}\n\n`) } catch (e) { this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)) }
    }
    const closeSSE = (subRedis: Redis, channel: string) => {
      if (closed) return
      closed = true
      subRedis.unsubscribe(channel).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
      subRedis.disconnect()
      res.end()
    }

    writeSSE({ type: 'connected', data: { taskId, status: taskData.status } })

    if (terminalStatuses.includes(taskData.status)) {
      if (taskData.result) writeSSE({ type: taskData.status, data: JSON.parse(taskData.result) })
      else if (taskData.error) writeSSE({ type: taskData.status, data: { error: taskData.error } })
      res.end()
      return
    }

    const subRedis = this.redis.duplicate()
    subRedis.on('error', e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    const channel = STRESS_PROGRESS_CH(taskId)

    subRedis.on('message', (_ch, message) => {
      try {
        const snap: ProgressSnapshot = JSON.parse(message)
        writeSSE(snap)
        if (terminalStatuses.includes(snap.type)) closeSSE(subRedis, channel)
      } catch (e) {
        this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
      }
    })

    await subRedis.subscribe(channel)

    const recheckData = await this.redis.hgetall(STRESS_TASK_KEY(taskId))
    if (terminalStatuses.includes(recheckData.status)) {
      if (recheckData.result) writeSSE({ type: recheckData.status, data: JSON.parse(recheckData.result) })
      else if (recheckData.error) writeSSE({ type: recheckData.status, data: { error: recheckData.error } })
      closeSSE(subRedis, channel)
      return
    }

    res.on('close', () => closeSSE(subRedis, channel))
  }

  // ========== 输入校验和上限 ==========

  private static VALID_MODES: ReadonlySet<string> = new Set(['count', 'duration', 'step', 'bandwidth', 'explore', 'socks_diag'])
  private static VALID_METHODS: ReadonlySet<string> = new Set(['HEAD', 'GET', 'POST', 'PUT', 'DELETE', 'OPTIONS'])

  private validateAndClamp(req: StressTestRequest) {
    const clamp = (val: number | undefined, min: number, def: number, max: number) => {
      const n = Number(val)
      return Math.min(Math.max(Number.isFinite(n) ? n : def, min), max)
    }

    req.targetUrl = typeof req.targetUrl === 'string' && req.targetUrl ? req.targetUrl : 'https://www.google.com'

    const method = typeof req.method === 'string' ? req.method.toUpperCase() : ''
    req.method = ProxyStressService.VALID_METHODS.has(method) ? method : 'HEAD'

    const mode = typeof req.mode === 'string' ? req.mode : ''
    if (!ProxyStressService.VALID_MODES.has(mode)) throw new BadRequestException(`无效的压测模式: ${mode || '(空)'}，可选: ${[...ProxyStressService.VALID_MODES].join(', ')}`)
    req.mode = mode as StressTestMode

    req.concurrency = clamp(req.concurrency, 1, 10, LIMITS.concurrency)
    req.totalCount = clamp(req.totalCount, 1, 100, LIMITS.totalCount)
    req.durationSec = clamp(req.durationSec, 1, 10, LIMITS.durationSec)
    req.timeoutSec = clamp(req.timeoutSec, 1, 15, LIMITS.timeoutSec)

    if (req.mode === 'step') {
      if (!Array.isArray(req.steps) || !req.steps.length) req.steps = [10, 50, 100, 200]
      req.steps = req.steps.slice(0, LIMITS.stepsLength).map(s => clamp(s, 1, 10, LIMITS.stepMax))
      req.stepSeconds = clamp(req.stepSeconds, 5, 10, LIMITS.stepSeconds)
    }
    if (req.mode === 'bandwidth') {
      req.bandwidthUrl = typeof req.bandwidthUrl === 'string' && req.bandwidthUrl ? req.bandwidthUrl : 'https://speed.cloudflare.com/__down?bytes=10000000'
      req.bandwidthSamples = clamp(req.bandwidthSamples, 1, 3, LIMITS.bandwidthSamples)
    }
    if (req.mode === 'explore') {
      req.errorThreshold = clamp(req.errorThreshold, 1, 15, 100)
      req.latencyThreshold = clamp(req.latencyThreshold, 100, 5000, 30000)
      req.stepSeconds = clamp(req.stepSeconds, 5, 10, LIMITS.stepSeconds)
    }
    if (req.mode === 'socks_diag') {
      req.socksSamples = clamp(req.socksSamples, 1, 5, LIMITS.socksSamples)
      req.keepAliveSec = clamp(req.keepAliveSec, 5, 30, LIMITS.keepAliveSec)
    }
  }

  // ========== 核心压测逻辑 ==========

  private async runStressTest(req: StressTestRequest, signal: AbortSignal, onProgress: ProgressCallback, tenantId: number): Promise<StressTestResult> {
    const proxy = await this.proxyRepo.findOneBy(tenantContext.isEnabled() ? { id: req.proxyId, tenantId } : { id: req.proxyId })
    if (!proxy) throw new Error(`代理 ${req.proxyId} 不存在`)

    this.logger.log(`开始压测: 代理=${proxy.name} mode=${req.mode} concurrency=${req.concurrency} target=${req.targetUrl}`)

    let result: StressTestResult
    switch (req.mode) {
      case 'step': result = await runStepMode(proxy, req, signal, onProgress, this.logger); break
      case 'duration': result = await runDurationMode(proxy, req, signal, onProgress); break
      case 'bandwidth': result = await runBandwidthMode(proxy, req, signal, onProgress); break
      case 'explore': result = await runExploreMode(proxy, req, signal, onProgress, this.logger); break
      case 'socks_diag': result = await runSocksDiagMode(proxy, req, signal, onProgress, this.logger); break
      default: result = await runCountMode(proxy, req, signal, onProgress); break
    }

    result.proxyId = proxy.id
    result.proxyName = proxy.name
    result.proxyUrl = maskProxyUrl(proxy.url)
    result.targetUrl = req.targetUrl
    result.mode = req.mode

    this.logger.log(`压测完成: 代理=${proxy.name} total=${result.totalRequests} success=${result.successCount} fail=${result.failCount} errorRate=${result.errorRate}% rps=${result.rps}`)
    return result
  }
}
