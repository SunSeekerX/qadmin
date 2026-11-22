import { Injectable, Logger, OnModuleDestroy, BadRequestException, ConflictException } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { Repository } from 'typeorm'
import * as http from 'node:http'
import * as https from 'node:https'
import * as net from 'node:net'
import * as tls from 'node:tls'
import * as crypto from 'node:crypto'
import { Response } from 'express'
import { InjectRedis } from '@nestjs-modules/ioredis'
import Redis from 'ioredis'
import { SocksClient, SocksClientOptions } from 'socks'
import { HttpsProxyAgent } from 'https-proxy-agent'
import { SocksProxyAgent } from 'socks-proxy-agent'

import { createSocksTlsAgent, connectSocksThroughTls } from './shared'
import { attachRedisConnLog } from 'src/common/redis_conn_log'
import * as tenantContext from 'src/common/tenant_context'
import { bizError } from 'src/common/i18n/error_code'
import { ProxyPool } from './proxy.entities'
import { ProxyStressKeys, ProxyStressKeyTTL, ProxyStressKeyLimits } from './proxy_redis_keys'

// ========== 模式定义 ==========

type StressTestMode = 'count' | 'duration' | 'step' | 'bandwidth' | 'explore' | 'socks_diag'

// ========== 预设目标 ==========

export interface PresetTarget {
  id: string
  label: string
  url: string
  method: string
}

const PRESET_TARGETS: PresetTarget[] = [
  { id: 'google', label: 'Google', url: 'https://www.google.com', method: 'HEAD' },
  { id: 'cloudflare', label: 'Cloudflare', url: 'https://1.1.1.1/cdn-cgi/trace', method: 'GET' },
  { id: 'openai', label: 'OpenAI API', url: 'https://api.openai.com/v1/models', method: 'GET' },
  { id: 'anthropic', label: 'Anthropic API', url: 'https://api.anthropic.com/v1/messages', method: 'GET' },
  { id: 'gemini', label: 'Gemini API', url: 'https://generativelanguage.googleapis.com/$discovery/rest', method: 'GET' },
  { id: 'httpbin', label: 'HTTPBin', url: 'https://httpbin.org/get', method: 'GET' },
]

// Redis key / TTL / limit 从 registry 引用
const { task: STRESS_TASK_KEY, progressChannel: STRESS_PROGRESS_CH, stopChannel: STRESS_STOP_CH, activeCount: STRESS_ACTIVE_COUNT } = ProxyStressKeys
const STRESS_TASK_TTL = ProxyStressKeyTTL.TASK
const MAX_CONCURRENT_TASKS = ProxyStressKeyLimits.MAX_CONCURRENT_TASKS
// 运行期间的续租间隔（秒）
const RENEW_INTERVAL_MS = 60_000
// activeCount 兜底 TTL，覆盖最长可能任务时长
const ACTIVE_COUNT_TTL = 30 * 60

// ========== 输入上限 ==========

const LIMITS = {
  concurrency: 500,
  totalCount: 100_000,
  durationSec: 300,
  timeoutSec: 60,
  stepSeconds: 60,
  bandwidthSamples: 20,
  socksSamples: 20,
  keepAliveSec: 120,
  stepsLength: 10,
  stepMax: 1000,
} as const

// ========== 请求/结果类型 ==========

export interface StressTestRequest {
  proxyId: number
  targetUrl: string
  method: string
  mode: StressTestMode
  concurrency: number
  totalCount: number
  durationSec: number
  timeoutSec: number
  steps: number[]
  stepSeconds: number
  bandwidthUrl: string
  bandwidthSamples: number
  errorThreshold: number
  latencyThreshold: number
  socksSamples: number
  keepAliveSec: number
}

interface StressTestResult {
  proxyId: number
  proxyName: string
  proxyUrl: string
  targetUrl: string
  mode: string
  durationMs: number
  concurrency: number
  totalRequests: number
  successCount: number
  failCount: number
  errorRate: number
  latencyMin: number
  latencyAvg: number
  latencyP50: number
  latencyP95: number
  latencyP99: number
  latencyMax: number
  latencyStdDev: number
  rps: number
  errorBreakdown: Record<string, number>
  steps?: StepResult[]
  bandwidth?: BandwidthResult
  socksDiag?: SocksDiagResult
  maxConcurrency?: number
}

interface StepResult {
  concurrency: number
  durationMs: number
  totalRequests: number
  successCount: number
  failCount: number
  errorRate: number
  latencyAvg: number
  latencyP50: number
  latencyP95: number
  latencyP99: number
  latencyMax: number
  latencyStdDev: number
  rps: number
  errorBreakdown: Record<string, number>
}

interface BandwidthResult {
  downloadBytes: number
  downloadTimeMs: number
  speedBytesPerSec: number
  speedMbps: number
  samples: number
  speedMinMbps: number
  speedMaxMbps: number
  speedAvgMbps: number
  speedStdDevMbps: number
}

interface SocksDiagResult {
  handshakeBreakdown: HandshakeBreakdown | null
  ipRotation: IPRotationResult | null
  dnsLeak: DNSLeakResult | null
  keepAlive: KeepAliveResult | null
  reuseTest: ReuseTestResult | null
}

interface HandshakeBreakdown {
  tcpConnectMs: number
  socksHandshakeMs: number
  tlsHandshakeMs: number
  firstByteMs: number
  totalMs: number
  samples: number
}

interface IPRotationResult {
  uniqueIps: string[]
  ipCount: number
  ipDist: Record<string, number>
  samples: number
}

interface DNSLeakResult {
  proxyScheme: string
  tunnelReachable: boolean
  proxyDnsWorks: boolean
  localResolverIp: string
  explanation: string
}

interface KeepAliveResult {
  durationSec: number
  disconnected: boolean
  disconnectAtMs: number
  requestsSent: number
  requestsOk: number
  error?: string
}

interface ReuseTestResult {
  newConnAvgMs: number
  reuseAvgMs: number
  speedupPercent: number
  samples: number
}

// ========== 进度快照 ==========

interface ProgressSnapshot {
  type: string
  completed?: number
  total?: number
  rps?: number
  errorRate?: number
  latencyAvg?: number
  latencyP95?: number
  concurrency?: number
  elapsedMs?: number
  data?: any
}

type ProgressCallback = (snapshot: ProgressSnapshot) => void

// ========== 延迟收集器 ==========

class LatencyCollector {
  private latencies: number[] = []
  private _successCount = 0
  private _failCount = 0
  private _errorBreakdown: Record<string, number> = {}

  get successCount() { return this._successCount }
  get failCount() { return this._failCount }
  get errorBreakdown() { return { ...this._errorBreakdown } }

  recordSuccess(latencyMs: number) {
    this.latencies.push(latencyMs)
    this._successCount++
  }

  recordError(errType: string, latencyMs: number) {
    if (latencyMs > 0) this.latencies.push(latencyMs)
    this._failCount++
    this._errorBreakdown[errType] = (this._errorBreakdown[errType] ?? 0) + 1
  }

  merge(other: LatencyCollector) {
    this.latencies.push(...other.latencies)
    this._successCount += other._successCount
    this._failCount += other._failCount
    for (const [k, v] of Object.entries(other._errorBreakdown)) {
      this._errorBreakdown[k] = (this._errorBreakdown[k] ?? 0) + v
    }
  }

  snapshot(startMs: number, total: number, concurrency: number): ProgressSnapshot {
    const completed = this._successCount + this._failCount
    const elapsedSec = (Date.now() - startMs) / 1000
    const rps = elapsedSec > 0 ? completed / elapsedSec : 0
    const errorRate = completed > 0 ? (this._failCount / completed) * 100 : 0
    let avgLatency = 0
    let p95 = 0
    if (this.latencies.length > 0) {
      const sorted = [...this.latencies].sort((a, b) => a - b)
      avgLatency = Math.round(sorted.reduce((s, v) => s + v, 0) / sorted.length)
      p95 = sorted[percentileIndex(sorted.length, 95)]
    }
    return {
      type: 'progress',
      completed,
      total,
      rps: round2(rps),
      errorRate: round2(errorRate),
      latencyAvg: avgLatency,
      latencyP95: p95,
      concurrency,
      elapsedMs: Date.now() - startMs,
    }
  }

  buildResult(elapsedMs: number, concurrency: number): StressTestResult {
    const total = this._successCount + this._failCount
    const errorRate = total > 0 ? (this._failCount / total) * 100 : 0
    const stats = computeLatencyStats(this.latencies)
    const rps = elapsedMs > 0 ? (total / elapsedMs) * 1000 : 0
    return {
      proxyId: 0, proxyName: '', proxyUrl: '', targetUrl: '', mode: '',
      durationMs: elapsedMs, concurrency,
      totalRequests: total, successCount: this._successCount, failCount: this._failCount,
      errorRate: round2(errorRate),
      latencyMin: stats.min, latencyAvg: stats.avg, latencyP50: stats.p50,
      latencyP95: stats.p95, latencyP99: stats.p99, latencyMax: stats.max,
      latencyStdDev: round2(stats.stdDev),
      rps: round2(rps),
      errorBreakdown: { ...this._errorBreakdown },
    }
  }

  buildStepResult(elapsedMs: number, concurrency: number): StepResult {
    const total = this._successCount + this._failCount
    const errorRate = total > 0 ? (this._failCount / total) * 100 : 0
    const stats = computeLatencyStats(this.latencies)
    const rps = elapsedMs > 0 ? (total / elapsedMs) * 1000 : 0
    return {
      concurrency, durationMs: elapsedMs,
      totalRequests: total, successCount: this._successCount, failCount: this._failCount,
      errorRate: round2(errorRate),
      latencyAvg: stats.avg, latencyP50: stats.p50, latencyP95: stats.p95,
      latencyP99: stats.p99, latencyMax: stats.max,
      latencyStdDev: round2(stats.stdDev),
      rps: round2(rps),
      errorBreakdown: { ...this._errorBreakdown },
    }
  }
}

// ========== 工具函数 ==========

const round2 = (n: number) => Math.round(n * 100) / 100

const percentileIndex = (n: number, p: number) => {
  const idx = Math.floor((n * p) / 100) - 1
  if (idx < 0) return 0
  if (idx >= n) return n - 1
  return idx
}

const computeLatencyStats = (latencies: number[]) => {
  if (latencies.length === 0) return { min: 0, avg: 0, p50: 0, p95: 0, p99: 0, max: 0, stdDev: 0 }
  const sorted = [...latencies].sort((a, b) => a - b)
  const n = sorted.length
  const sum = sorted.reduce((s, v) => s + v, 0)
  const avg = Math.round(sum / n)
  let variance = 0
  for (const v of sorted) {
    const diff = v - avg
    variance += diff * diff
  }
  return {
    min: sorted[0], avg,
    p50: sorted[percentileIndex(n, 50)],
    p95: sorted[percentileIndex(n, 95)],
    p99: sorted[percentileIndex(n, 99)],
    max: sorted[n - 1],
    stdDev: Math.sqrt(variance / n),
  }
}

const maskProxyUrl = (rawUrl: string): string => {
  try {
    const u = new URL(rawUrl)
    if (u.username) u.username = '***'
    if (u.password) u.password = '***'
    return u.toString()
  } catch (e) {
    return rawUrl
  }
}

const classifyError = (err: Error): string => {
  const msg = err.message || ''
  if (/timeout|ETIMEDOUT|deadline/i.test(msg)) return 'timeout'
  if (/ECONNREFUSED|connection refused/i.test(msg)) return 'conn_refused'
  if (/socks/i.test(msg)) return 'socks_error'
  if (/tls|certificate|x509/i.test(msg)) return 'tls_error'
  if (/ENOTFOUND|no such host|getaddrinfo/i.test(msg)) return 'dns_error'
  if (/ECONNRESET|broken pipe|EOF/i.test(msg)) return 'conn_reset'
  if (/EMFILE|too many open/i.test(msg)) return 'fd_exhaustion'
  return 'other'
}

const doRequest = async (method: string, targetUrl: string, agent: http.Agent | https.Agent, timeoutMs: number, collector: LatencyCollector, signal: AbortSignal) => {
  const start = Date.now()
  try {
    const response = await new Promise<http.IncomingMessage>((resolve, reject) => {
      const u = new URL(targetUrl)
      const isHttps = u.protocol === 'https:'
      const opts: https.RequestOptions = {
        method, hostname: u.hostname, port: u.port || (isHttps ? 443 : 80),
        path: u.pathname + u.search, agent, timeout: timeoutMs, signal,
      }
      const req = (isHttps ? https : http).request(opts, resolve)
      req.on('error', reject)
      req.on('timeout', () => { req.destroy(new Error('timeout')); reject(new Error('timeout')) })
      req.end()
    })
    await new Promise<void>((resolve) => { response.resume(); response.on('end', resolve); response.on('error', resolve) })
    const latency = Date.now() - start
    if (response.statusCode! >= 200 && response.statusCode! < 400) {
      collector.recordSuccess(latency)
    } else {
      collector.recordError(`http_${response.statusCode}`, latency)
    }
  } catch (err: any) {
    if (signal.aborted) return
    collector.recordError(classifyError(err), Date.now() - start)
  }
}

const buildStressAgent = (proxyUrl: string): https.Agent => {
  const u = new URL(proxyUrl)
  const scheme = u.protocol.replace(':', '').toLowerCase()
  if (scheme === 'socks5+tls') return createSocksTlsAgent(proxyUrl)
  if (scheme === 'socks5' || scheme === 'socks5h') {
    return new SocksProxyAgent(proxyUrl) as unknown as https.Agent
  }
  return new HttpsProxyAgent(proxyUrl, { keepAlive: true }) as unknown as https.Agent
}

const buildNoKeepAliveAgent = (proxyUrl: string): https.Agent => {
  const u = new URL(proxyUrl)
  const scheme = u.protocol.replace(':', '').toLowerCase()
  if (scheme === 'socks5+tls') return createSocksTlsAgent(proxyUrl)
  if (scheme === 'socks5' || scheme === 'socks5h') {
    return new SocksProxyAgent(proxyUrl) as unknown as https.Agent
  }
  return new HttpsProxyAgent(proxyUrl, { keepAlive: false }) as unknown as https.Agent
}

const runConcurrent = async (count: number, concurrency: number, fn: () => Promise<void>, signal: AbortSignal) => {
  let completed = 0
  const run = async () => {
    while (completed < count && !signal.aborted) {
      completed++
      await fn()
    }
  }
  await Promise.all(Array.from({ length: Math.min(concurrency, count) }, () => run()))
}

const runForDuration = async (durationMs: number, concurrency: number, fn: () => Promise<void>, signal: AbortSignal) => {
  const deadline = Date.now() + durationMs
  const run = async () => {
    while (Date.now() < deadline && !signal.aborted) { await fn() }
  }
  await Promise.all(Array.from({ length: concurrency }, () => run()))
}

// HTTP 工具（模块级复用）
const httpRequest = (method: string, url: string, agent: https.Agent | http.Agent, timeoutMs: number, signal: AbortSignal): Promise<{ statusCode: number; body: string }> =>
  new Promise((resolve, reject) => {
    const u = new URL(url)
    const isHttps = u.protocol === 'https:'
    const opts: https.RequestOptions = { method, hostname: u.hostname, port: u.port || (isHttps ? 443 : 80), path: u.pathname + u.search, agent, timeout: timeoutMs, signal }
    const req = (isHttps ? https : http).request(opts, (res) => {
      let body = ''
      res.on('data', (chunk: Buffer) => { body += chunk.toString() })
      res.on('end', () => resolve({ statusCode: res.statusCode!, body }))
      res.on('error', reject)
    })
    req.on('error', reject)
    req.on('timeout', () => { req.destroy(new Error('timeout')); reject(new Error('timeout')) })
    req.end()
  })

const downloadFull = (url: string, agent: https.Agent, timeoutMs: number, signal: AbortSignal): Promise<{ bytes: number; timeMs: number }> =>
  new Promise((resolve, reject) => {
    const start = Date.now()
    const u = new URL(url)
    const isHttps = u.protocol === 'https:'
    const opts: https.RequestOptions = { method: 'GET', hostname: u.hostname, port: u.port || (isHttps ? 443 : 80), path: u.pathname + u.search, agent, timeout: timeoutMs, signal }
    const req = (isHttps ? https : http).request(opts, (res) => {
      let bytes = 0
      res.on('data', (chunk: Buffer) => { bytes += chunk.length })
      res.on('end', () => resolve({ bytes, timeMs: Date.now() - start }))
      res.on('error', reject)
    })
    req.on('error', reject)
    req.on('timeout', () => { req.destroy(new Error('timeout')); reject(new Error('timeout')) })
    req.end()
  })

// ========== 服务 ==========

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
    // 本 worker 直接 abort
    const local = this.localTasks.get(taskId)
    if (local) {
      local.abort.abort()
      return null
    }
    // 查 Redis，幂等语义：已经不在跑就视为成功
    if (task.status !== 'running') return null
    // 通过 pub/sub 通知运行该任务的 worker 停止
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

    // 初次读取已是终态
    if (terminalStatuses.includes(taskData.status)) {
      if (taskData.result) writeSSE({ type: taskData.status, data: JSON.parse(taskData.result) })
      else if (taskData.error) writeSSE({ type: taskData.status, data: { error: taskData.error } })
      res.end()
      return
    }

    // 先订阅 pub/sub，再回读终态，消除竞态窗口
    const subRedis = this.redis.duplicate()
    subRedis.on('error', e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))) // 每请求短连: 只防 unhandled error + 留完整堆栈, 不挂 close/reconnecting(频繁建销会刷噪音)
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

    // 订阅建立后回读一次终态，补发在"初次读取 → subscribe"窗口间完成的任务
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
    // NaN 安全的 clamp：非有限数视为 undefined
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
      case 'step': result = await this.runStepMode(proxy, req, signal, onProgress); break
      case 'duration': result = await this.runDurationMode(proxy, req, signal, onProgress); break
      case 'bandwidth': result = await this.runBandwidthMode(proxy, req, signal, onProgress); break
      case 'explore': result = await this.runExploreMode(proxy, req, signal, onProgress); break
      case 'socks_diag': result = await this.runSocksDiagMode(proxy, req, signal, onProgress); break
      default: result = await this.runCountMode(proxy, req, signal, onProgress); break
    }

    result.proxyId = proxy.id
    result.proxyName = proxy.name
    result.proxyUrl = maskProxyUrl(proxy.url)
    result.targetUrl = req.targetUrl
    result.mode = req.mode

    this.logger.log(`压测完成: 代理=${proxy.name} total=${result.totalRequests} success=${result.successCount} fail=${result.failCount} errorRate=${result.errorRate}% rps=${result.rps}`)
    return result
  }

  // ========== 定量模式 ==========

  private async runCountMode(proxy: ProxyPool, req: StressTestRequest, signal: AbortSignal, onProgress: ProgressCallback): Promise<StressTestResult> {
    const agent = buildStressAgent(proxy.url)
    const collector = new LatencyCollector()
    const startMs = Date.now()
    const progressTimer = setInterval(() => {
      if (!signal.aborted) onProgress(collector.snapshot(startMs, req.totalCount, req.concurrency))
    }, 1000)
    await runConcurrent(req.totalCount, req.concurrency, () => doRequest(req.method, req.targetUrl, agent, req.timeoutSec * 1000, collector, signal), signal)
    clearInterval(progressTimer)
    agent.destroy()
    return collector.buildResult(Date.now() - startMs, req.concurrency)
  }

  // ========== 定时模式 ==========

  private async runDurationMode(proxy: ProxyPool, req: StressTestRequest, signal: AbortSignal, onProgress: ProgressCallback): Promise<StressTestResult> {
    const agent = buildStressAgent(proxy.url)
    const collector = new LatencyCollector()
    const startMs = Date.now()
    const progressTimer = setInterval(() => {
      if (!signal.aborted) onProgress(collector.snapshot(startMs, 0, req.concurrency))
    }, 1000)
    await runForDuration(req.durationSec * 1000, req.concurrency, () => doRequest(req.method, req.targetUrl, agent, req.timeoutSec * 1000, collector, signal), signal)
    clearInterval(progressTimer)
    agent.destroy()
    return collector.buildResult(Date.now() - startMs, req.concurrency)
  }

  // ========== 阶梯模式 ==========

  private async runStepMode(proxy: ProxyPool, req: StressTestRequest, signal: AbortSignal, onProgress: ProgressCallback): Promise<StressTestResult> {
    const agent = buildStressAgent(proxy.url)
    const allCollector = new LatencyCollector()
    const totalStartMs = Date.now()
    const stepResults: StepResult[] = []

    for (const concurrency of req.steps) {
      if (concurrency < 1 || signal.aborted) continue
      const stepCollector = new LatencyCollector()
      const stepStartMs = Date.now()
      this.logger.log(`阶梯压测: 代理=${proxy.name} 并发=${concurrency} 持续=${req.stepSeconds}s`)
      const progressTimer = setInterval(() => {
        if (!signal.aborted) { const snap = stepCollector.snapshot(stepStartMs, 0, concurrency); snap.type = 'progress'; onProgress(snap) }
      }, 1000)
      await runForDuration(req.stepSeconds * 1000, concurrency, () => doRequest(req.method, req.targetUrl, agent, req.timeoutSec * 1000, stepCollector, signal), signal)
      clearInterval(progressTimer)
      const stepRes = stepCollector.buildStepResult(Date.now() - stepStartMs, concurrency)
      stepResults.push(stepRes)
      allCollector.merge(stepCollector)
      onProgress({ type: 'step_complete', data: stepRes })
    }

    agent.destroy()
    const finalConcurrency = stepResults.length > 0 ? stepResults[stepResults.length - 1].concurrency : 0
    const result = allCollector.buildResult(Date.now() - totalStartMs, finalConcurrency)
    result.steps = stepResults
    return result
  }

  // ========== 探索模式 ==========

  private async runExploreMode(proxy: ProxyPool, req: StressTestRequest, signal: AbortSignal, onProgress: ProgressCallback): Promise<StressTestResult> {
    const agent = buildStressAgent(proxy.url)
    const allCollector = new LatencyCollector()
    const totalStartMs = Date.now()
    const stepResults: StepResult[] = []
    let maxConcurrency = 0
    const deadline = Date.now() + req.durationSec * 1000

    let concurrency = 5
    while (!signal.aborted && Date.now() < deadline) {
      const stepCollector = new LatencyCollector()
      const stepStartMs = Date.now()
      this.logger.log(`探索模式: 代理=${proxy.name} 并发=${concurrency}`)
      const remainMs = Math.min(req.stepSeconds * 1000, deadline - Date.now())
      if (remainMs <= 0) break
      const progressTimer = setInterval(() => {
        if (!signal.aborted) { const snap = stepCollector.snapshot(stepStartMs, 0, concurrency); snap.type = 'progress'; onProgress(snap) }
      }, 1000)
      await runForDuration(remainMs, concurrency, () => doRequest(req.method, req.targetUrl, agent, req.timeoutSec * 1000, stepCollector, signal), signal)
      clearInterval(progressTimer)
      const stepRes = stepCollector.buildStepResult(Date.now() - stepStartMs, concurrency)
      stepResults.push(stepRes)
      allCollector.merge(stepCollector)
      onProgress({ type: 'step_complete', data: stepRes })

      if (stepRes.errorRate > req.errorThreshold || stepRes.latencyP95 > req.latencyThreshold) {
        this.logger.log(`探索模式停止: 并发=${concurrency} 错误率=${stepRes.errorRate}% P95=${stepRes.latencyP95}ms`)
        break
      }
      maxConcurrency = concurrency
      concurrency *= 2
    }

    agent.destroy()
    const finalConcurrency = maxConcurrency || (stepResults.length > 0 ? stepResults[0].concurrency : 0)
    const result = allCollector.buildResult(Date.now() - totalStartMs, finalConcurrency)
    result.steps = stepResults
    result.maxConcurrency = maxConcurrency
    return result
  }

  // ========== 带宽模式 ==========

  private async runBandwidthMode(proxy: ProxyPool, req: StressTestRequest, signal: AbortSignal, onProgress: ProgressCallback): Promise<StressTestResult> {
    const timeoutMs = Math.max(req.timeoutSec * 1000, 60000)
    const agent = buildStressAgent(proxy.url)
    const collector = new LatencyCollector()
    const speeds: number[] = []
    let totalBytes = 0, totalTimeMs = 0
    const startMs = Date.now()

    for (let i = 0; i < req.bandwidthSamples && !signal.aborted; i++) {
      const dlStart = Date.now()
      try {
        const { bytes, timeMs } = await downloadFull(req.bandwidthUrl, agent, timeoutMs, signal)
        collector.recordSuccess(timeMs)
        totalBytes += bytes
        totalTimeMs += timeMs
        if (timeMs > 0) speeds.push((bytes * 8) / (timeMs / 1000) / 1_000_000)
      } catch (err: any) {
        if (signal.aborted) break
        collector.recordError(classifyError(err), Date.now() - dlStart)
      }
      onProgress({ type: 'progress', completed: i + 1, total: req.bandwidthSamples, elapsedMs: Date.now() - startMs })
    }

    agent.destroy()
    const result = collector.buildResult(Date.now() - startMs, 1)
    if (speeds.length > 0) {
      const sum = speeds.reduce((s, v) => s + v, 0)
      const avg = sum / speeds.length
      let minS = speeds[0], maxS = speeds[0]
      for (const sp of speeds) { if (sp < minS) minS = sp; if (sp > maxS) maxS = sp }
      let variance = 0
      for (const sp of speeds) { const diff = sp - avg; variance += diff * diff }
      result.bandwidth = {
        downloadBytes: totalBytes, downloadTimeMs: totalTimeMs,
        speedBytesPerSec: totalTimeMs > 0 ? Math.round((totalBytes * 1000) / totalTimeMs) : 0,
        speedMbps: round2(avg), samples: speeds.length,
        speedMinMbps: round2(minS), speedMaxMbps: round2(maxS), speedAvgMbps: round2(avg),
        speedStdDevMbps: round2(Math.sqrt(variance / speeds.length)),
      }
    }
    return result
  }

  // ========== SOCKS 诊断模式 ==========

  private async runSocksDiagMode(proxy: ProxyPool, req: StressTestRequest, signal: AbortSignal, onProgress: ProgressCallback): Promise<StressTestResult> {
    const u = new URL(proxy.url)
    const scheme = u.protocol.replace(':', '').toLowerCase()
    if (scheme !== 'socks5' && scheme !== 'socks5h' && scheme !== 'socks5+tls') throw new Error(`SOCKS 诊断仅支持 SOCKS5/SOCKS5h/SOCKS5+TLS 代理，当前协议: ${scheme}`)

    const result: StressTestResult = {
      proxyId: 0, proxyName: '', proxyUrl: '', targetUrl: '', mode: 'socks_diag',
      durationMs: 0, concurrency: 0, totalRequests: 0, successCount: 0, failCount: 0, errorRate: 0,
      latencyMin: 0, latencyAvg: 0, latencyP50: 0, latencyP95: 0, latencyP99: 0, latencyMax: 0,
      latencyStdDev: 0, rps: 0, errorBreakdown: {},
      socksDiag: { handshakeBreakdown: null, ipRotation: null, dnsLeak: null, keepAlive: null, reuseTest: null },
    }
    const startMs = Date.now()
    let currentStep = 0
    const report = (msg: string) => {
      currentStep++
      onProgress({ type: 'progress', completed: currentStep, total: 5, elapsedMs: Date.now() - startMs, data: { phase: msg } })
    }

    report('握手延迟拆分')
    if (!signal.aborted) result.socksDiag!.handshakeBreakdown = await this.measureHandshake(u, req, signal)
    report('IP 轮转检测')
    if (!signal.aborted) result.socksDiag!.ipRotation = await this.measureIPRotation(proxy.url, req, signal)
    report('DNS 泄漏检测')
    if (!signal.aborted) result.socksDiag!.dnsLeak = await this.measureDNSLeak(proxy.url, req, signal)
    report('长连接稳定性')
    if (!signal.aborted) result.socksDiag!.keepAlive = await this.measureKeepAlive(u, req, signal)
    report('连接复用测试')
    if (!signal.aborted) result.socksDiag!.reuseTest = await this.measureReuse(proxy.url, req, signal)

    result.durationMs = Date.now() - startMs
    return result
  }

  // 握手延迟拆分：TCP(+TLS-to-proxy) -> SOCKS -> TLS-to-target -> 首字节
  private async measureHandshake(proxyU: URL, req: StressTestRequest, signal: AbortSignal): Promise<HandshakeBreakdown> {
    let tcpTotal = 0, socksTotal = 0, tlsTotal = 0, fbTotal = 0, samples = 0
    const targetHost = 'www.google.com'
    const proxyHost = proxyU.hostname
    const proxyPort = parseInt(proxyU.port) || 1080
    const useTls = proxyU.protocol === 'socks5+tls:'

    for (let i = 0; i < req.socksSamples && !signal.aborted; i++) {
      try {
        // TCP 连接（socks5+tls 时包含到代理的 TLS 握手）
        const tcpStart = Date.now()
        const baseConn: net.Socket = useTls
          ? await new Promise<tls.TLSSocket>((resolve, reject) => {
              const s = tls.connect(proxyPort, proxyHost, { servername: proxyHost, rejectUnauthorized: false }, () => resolve(s))
              s.on('error', reject)
              setTimeout(() => { s.destroy(); reject(new Error('tls-to-proxy timeout')) }, 10000)
            })
          : await new Promise<net.Socket>((resolve, reject) => {
              const socket = net.createConnection({ host: proxyHost, port: proxyPort, timeout: 10000 }, () => resolve(socket))
              socket.on('error', reject)
              socket.on('timeout', () => { socket.destroy(); reject(new Error('tcp timeout')) })
            })
        const tcpMs = Date.now() - tcpStart

        const socksStart = Date.now()
        const socksOpts: SocksClientOptions = {
          existing_socket: baseConn,
          proxy: { host: proxyHost, port: proxyPort, type: 5, userId: proxyU.username ? decodeURIComponent(proxyU.username) : undefined, password: proxyU.password ? decodeURIComponent(proxyU.password) : undefined },
          command: 'connect', destination: { host: targetHost, port: 443 }, timeout: 10000,
        }
        const { socket: socksSocket } = await SocksClient.createConnection(socksOpts)
        const socksMs = Date.now() - socksStart

        const tlsStart = Date.now()
        const tlsSocket = await new Promise<tls.TLSSocket>((resolve, reject) => {
          const s = tls.connect({ socket: socksSocket, servername: targetHost }, () => resolve(s))
          s.on('error', reject)
        })
        const tlsMs = Date.now() - tlsStart

        const fbStart = Date.now()
        tlsSocket.write(`HEAD / HTTP/1.1\r\nHost: ${targetHost}\r\nConnection: close\r\n\r\n`)
        const fbMs = await new Promise<number>((resolve, reject) => {
          const timer = setTimeout(() => reject(new Error('first byte timeout')), 10000)
          tlsSocket.once('data', () => { clearTimeout(timer); resolve(Date.now() - fbStart) })
          tlsSocket.once('error', (e) => { clearTimeout(timer); reject(e) })
        })
        tlsSocket.destroy()

        tcpTotal += tcpMs; socksTotal += socksMs; tlsTotal += tlsMs; fbTotal += fbMs; samples++
      } catch (e) {
        this.logger.debug(`握手测量样本 ${i} 失败: ${(e as Error).message}`)
      }
    }

    if (samples === 0) return { tcpConnectMs: 0, socksHandshakeMs: 0, tlsHandshakeMs: 0, firstByteMs: 0, totalMs: 0, samples: 0 }
    return {
      tcpConnectMs: Math.round(tcpTotal / samples), socksHandshakeMs: Math.round(socksTotal / samples),
      tlsHandshakeMs: Math.round(tlsTotal / samples), firstByteMs: Math.round(fbTotal / samples),
      totalMs: Math.round((tcpTotal + socksTotal + tlsTotal + fbTotal) / samples), samples,
    }
  }

  // IP 轮转检测
  private async measureIPRotation(proxyUrl: string, req: StressTestRequest, signal: AbortSignal): Promise<IPRotationResult> {
    const agent = buildStressAgent(proxyUrl)
    const ipDist: Record<string, number> = {}
    let samples = 0

    for (let i = 0; i < req.socksSamples * 2 && !signal.aborted; i++) {
      try {
        const { body } = await httpRequest('GET', 'http://ip-api.com/json/?fields=query', agent, 10000, signal)
        const data = JSON.parse(body)
        if (data.query) { ipDist[data.query] = (ipDist[data.query] ?? 0) + 1; samples++ }
      } catch (e) {
        this.logger.debug(`IP 轮转检测请求失败: ${(e as Error).message}`)
      }
      await new Promise(r => setTimeout(r, 200))
    }

    agent.destroy()
    const uniqueIps = Object.keys(ipDist)
    return { uniqueIps, ipCount: uniqueIps.length, ipDist, samples }
  }

  // DNS 诊断 — 分离"隧道可达"和"代理端 DNS 解析"两个独立测试
  // 测试 1: SOCKS CONNECT 到 IP:port → 纯测隧道，不依赖 DNS 也不依赖 HTTP/TLS
  // 测试 2: SOCKS5h + 域名目标 → 依赖代理端 DNS 解析 + HTTP
  // 两者对比可区分：隧道不通 vs 隧道通但代理端 DNS 不可用
  private async measureDNSLeak(proxyUrl: string, _req: StressTestRequest, _signal: AbortSignal): Promise<DNSLeakResult> {
    const proxyU = new URL(proxyUrl)
    const proxyScheme = proxyU.protocol.replace(':', '').toLowerCase()
    const result: DNSLeakResult = { proxyScheme, tunnelReachable: false, proxyDnsWorks: false, localResolverIp: '', explanation: '' }

    const proxyHost = proxyU.hostname
    const proxyPort = parseInt(proxyU.port) || 1080

    const useTls = proxyU.protocol === 'socks5+tls:'
    const socksConnect = (destination: { host: string; port: number }) =>
      useTls
        ? connectSocksThroughTls(proxyU, destination, 10000)
        : SocksClient.createConnection({
            proxy: { host: proxyHost, port: proxyPort, type: 5, userId: proxyU.username ? decodeURIComponent(proxyU.username) : undefined, password: proxyU.password ? decodeURIComponent(proxyU.password) : undefined },
            command: 'connect', destination, timeout: 10000,
          }).then(({ socket }) => socket)

    // 测试 1: 隧道可达（SOCKS CONNECT 到 IP:port，不走 HTTP/TLS，不依赖 DNS）
    try {
      const socket = await socksConnect({ host: '1.1.1.1', port: 443 })
      socket.destroy()
      result.tunnelReachable = true
    } catch (e) {
      this.logger.debug(`SOCKS5 隧道测试失败 (CONNECT IP:port): ${(e as Error).message}`)
    }

    // 测试 2: 代理端 DNS 解析（SOCKS CONNECT 域名目标，代理需要解析 www.google.com）
    try {
      const dnsSocket = await socksConnect({ host: 'www.google.com', port: 443 })
      dnsSocket.destroy()
      result.proxyDnsWorks = true
    } catch (e) {
      this.logger.debug(`SOCKS5 DNS CONNECT 测试失败 (域名目标): ${(e as Error).message}`)
    }

    // 本地 DNS 解析器身份
    const { promises: dns } = await import('node:dns')
    try {
      const txtRecords = await dns.resolveTxt('o-o.myaddr.l.google.com')
      if (txtRecords.length > 0) result.localResolverIp = txtRecords[0].join('')
    } catch (e) {
      this.logger.debug(`本地 DNS 解析器身份查询失败: ${(e as Error).message}`)
    }

    // 结论：基于协议事实 + 分离的测试结果
    // socks5+tls 的 connectSocksThroughTls 把域名直接交给代理端 SOCKS5 CONNECT，DNS 行为等价于 socks5h
    const isRemoteDns = proxyScheme === 'socks5h' || proxyScheme === 'socks5+tls'
    if (isRemoteDns && result.proxyDnsWorks) {
      result.explanation = `代理配置为 ${proxyScheme}，域名 CONNECT 成功，DNS 由代理端解析，本地网络不可见 DNS 查询`
    } else if (isRemoteDns && !result.proxyDnsWorks && result.tunnelReachable) {
      result.explanation = `代理配置为 ${proxyScheme}，IP 隧道可达但域名 CONNECT 失败，可能与代理端 DNS、目标连通性或代理 ACL 策略有关`
    } else if (isRemoteDns && !result.tunnelReachable) {
      result.explanation = `代理配置为 ${proxyScheme}，但 IP 隧道不可达，请检查代理连通性`
    } else if (!isRemoteDns && result.proxyDnsWorks) {
      const resolver = result.localResolverIp ? `（查询经过 ${result.localResolverIp}）` : ''
      result.explanation = `代理配置为 ${proxyScheme}，DNS 由本地解析${resolver}，对本地网络可见。域名 CONNECT 测试成功，该代理支持 SOCKS5h 模式，建议切换为 socks5h:// 以避免 DNS 泄漏`
    } else if (!isRemoteDns && result.tunnelReachable && !result.proxyDnsWorks) {
      result.explanation = `代理配置为 ${proxyScheme}，DNS 由本地解析。IP 隧道可达但域名 CONNECT 失败，可能与代理端 DNS、目标连通性或代理 ACL 策略有关`
    } else {
      result.explanation = `代理配置为 ${proxyScheme}，DNS 由本地解析。IP 隧道不可达，无法测试域名 CONNECT 能力`
    }
    return result
  }

  // 长连接稳定性
  private async measureKeepAlive(proxyU: URL, req: StressTestRequest, signal: AbortSignal): Promise<KeepAliveResult> {
    const result: KeepAliveResult = { durationSec: req.keepAliveSec, disconnected: false, disconnectAtMs: 0, requestsSent: 0, requestsOk: 0 }
    const proxyHost = proxyU.hostname
    const proxyPort = parseInt(proxyU.port) || 1080
    const targetHost = 'www.google.com'
    const useTls = proxyU.protocol === 'socks5+tls:'

    try {
      const socksSocket = useTls
        ? await connectSocksThroughTls(proxyU, { host: targetHost, port: 443 }, 10000)
        : (await SocksClient.createConnection({
            proxy: { host: proxyHost, port: proxyPort, type: 5, userId: proxyU.username ? decodeURIComponent(proxyU.username) : undefined, password: proxyU.password ? decodeURIComponent(proxyU.password) : undefined },
            command: 'connect', destination: { host: targetHost, port: 443 }, timeout: 10000,
          })).socket
      const tlsSocket = await new Promise<tls.TLSSocket>((resolve, reject) => {
        const s = tls.connect({ socket: socksSocket, servername: targetHost }, () => resolve(s))
        s.on('error', reject)
      })

      const startMs = Date.now()
      const deadlineMs = startMs + req.keepAliveSec * 1000
      while (Date.now() < deadlineMs && !signal.aborted) {
        await new Promise(r => setTimeout(r, 3000))
        if (Date.now() >= deadlineMs || signal.aborted) break
        try {
          tlsSocket.write(`HEAD / HTTP/1.1\r\nHost: ${targetHost}\r\n\r\n`)
          result.requestsSent++
          await new Promise<void>((resolve, reject) => {
            const timer = setTimeout(() => reject(new Error('read timeout')), 5000)
            tlsSocket.once('data', () => { clearTimeout(timer); result.requestsOk++; resolve() })
            tlsSocket.once('error', (e) => { clearTimeout(timer); reject(e) })
          })
        } catch (err: any) {
          result.disconnected = true
          result.disconnectAtMs = Date.now() - startMs
          result.error = err.message
          tlsSocket.destroy()
          return result
        }
      }
      tlsSocket.destroy()
    } catch (err: any) {
      result.error = err.message
    }
    return result
  }

  // 连接复用测试
  private async measureReuse(proxyUrl: string, req: StressTestRequest, signal: AbortSignal): Promise<ReuseTestResult> {
    const timeoutMs = req.timeoutSec * 1000
    const samples = req.socksSamples

    let newConnTotal = 0, newConnSamples = 0
    for (let i = 0; i < samples && !signal.aborted; i++) {
      const agent = buildNoKeepAliveAgent(proxyUrl)
      const start = Date.now()
      try {
        await httpRequest('HEAD', 'https://www.google.com', agent, timeoutMs, signal)
        newConnTotal += Date.now() - start
        newConnSamples++
      } catch (e) {
        this.logger.debug(`连接复用测试(新建)失败: ${(e as Error).message}`)
      }
      agent.destroy()
    }

    let reuseTotal = 0, reuseSamples = 0
    const reuseAgent = buildStressAgent(proxyUrl)
    for (let i = 0; i < samples && !signal.aborted; i++) {
      const start = Date.now()
      try {
        await httpRequest('HEAD', 'https://www.google.com', reuseAgent, timeoutMs, signal)
        reuseTotal += Date.now() - start
        reuseSamples++
      } catch (e) {
        this.logger.debug(`连接复用测试(复用)失败: ${(e as Error).message}`)
      }
    }
    reuseAgent.destroy()

    const result: ReuseTestResult = { newConnAvgMs: 0, reuseAvgMs: 0, speedupPercent: 0, samples }
    if (newConnSamples > 0) result.newConnAvgMs = Math.round(newConnTotal / newConnSamples)
    if (reuseSamples > 0) result.reuseAvgMs = Math.round(reuseTotal / reuseSamples)
    if (result.newConnAvgMs > 0 && result.reuseAvgMs > 0) {
      result.speedupPercent = round2(((result.newConnAvgMs - result.reuseAvgMs) / result.newConnAvgMs) * 100)
    }
    return result
  }
}
