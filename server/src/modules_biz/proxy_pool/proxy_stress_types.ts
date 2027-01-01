import * as http from 'node:http'
import * as https from 'node:https'
import { HttpsProxyAgent } from 'https-proxy-agent'
import { SocksProxyAgent } from 'socks-proxy-agent'

import { createSocksTlsAgent } from './shared'

// ========== 模式定义 ==========

export type StressTestMode = 'count' | 'duration' | 'step' | 'bandwidth' | 'explore' | 'socks_diag'

// ========== 预设目标 ==========

export interface PresetTarget {
  id: string
  label: string
  url: string
  method: string
}

export const PRESET_TARGETS: PresetTarget[] = [
  { id: 'google', label: 'Google', url: 'https://www.google.com', method: 'HEAD' },
  { id: 'cloudflare', label: 'Cloudflare', url: 'https://1.1.1.1/cdn-cgi/trace', method: 'GET' },
  { id: 'openai', label: 'OpenAI API', url: 'https://api.openai.com/v1/models', method: 'GET' },
  { id: 'anthropic', label: 'Anthropic API', url: 'https://api.anthropic.com/v1/messages', method: 'GET' },
  { id: 'gemini', label: 'Gemini API', url: 'https://generativelanguage.googleapis.com/$discovery/rest', method: 'GET' },
  { id: 'httpbin', label: 'HTTPBin', url: 'https://httpbin.org/get', method: 'GET' },
]

// ========== 输入上限 ==========

export const LIMITS = {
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

export interface StressTestResult {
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

export interface StepResult {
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

export interface BandwidthResult {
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

export interface SocksDiagResult {
  handshakeBreakdown: HandshakeBreakdown | null
  ipRotation: IPRotationResult | null
  dnsLeak: DNSLeakResult | null
  keepAlive: KeepAliveResult | null
  reuseTest: ReuseTestResult | null
}

export interface HandshakeBreakdown {
  tcpConnectMs: number
  socksHandshakeMs: number
  tlsHandshakeMs: number
  firstByteMs: number
  totalMs: number
  samples: number
}

export interface IPRotationResult {
  uniqueIps: string[]
  ipCount: number
  ipDist: Record<string, number>
  samples: number
}

export interface DNSLeakResult {
  proxyScheme: string
  tunnelReachable: boolean
  proxyDnsWorks: boolean
  localResolverIp: string
  explanation: string
}

export interface KeepAliveResult {
  durationSec: number
  disconnected: boolean
  disconnectAtMs: number
  requestsSent: number
  requestsOk: number
  error?: string
}

export interface ReuseTestResult {
  newConnAvgMs: number
  reuseAvgMs: number
  speedupPercent: number
  samples: number
}

// ========== 进度快照 ==========

export interface ProgressSnapshot {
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

export type ProgressCallback = (snapshot: ProgressSnapshot) => void

// ========== 工具函数 ==========

export const round2 = (n: number) => Math.round(n * 100) / 100

const percentileIndex = (n: number, p: number) => {
  const idx = Math.floor((n * p) / 100) - 1
  if (idx < 0) return 0
  if (idx >= n) return n - 1
  return idx
}

export const computeLatencyStats = (latencies: number[]) => {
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

// ========== 延迟收集器 ==========

export class LatencyCollector {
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

// ========== HTTP / Agent 原语 ==========

export const classifyError = (err: Error): string => {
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

export const doRequest = async (method: string, targetUrl: string, agent: http.Agent | https.Agent, timeoutMs: number, collector: LatencyCollector, signal: AbortSignal) => {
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

export const buildStressAgent = (proxyUrl: string, keepAlive = true): https.Agent => {
  const u = new URL(proxyUrl)
  const scheme = u.protocol.replace(':', '').toLowerCase()
  if (scheme === 'socks5+tls') return createSocksTlsAgent(proxyUrl)
  if (scheme === 'socks5' || scheme === 'socks5h') {
    return new SocksProxyAgent(proxyUrl) as unknown as https.Agent
  }
  return new HttpsProxyAgent(proxyUrl, { keepAlive }) as unknown as https.Agent
}

export const runConcurrent = async (count: number, concurrency: number, fn: () => Promise<void>, signal: AbortSignal) => {
  let completed = 0
  const run = async () => {
    while (completed < count && !signal.aborted) {
      completed++
      await fn()
    }
  }
  await Promise.all(Array.from({ length: Math.min(concurrency, count) }, () => run()))
}

export const runForDuration = async (durationMs: number, concurrency: number, fn: () => Promise<void>, signal: AbortSignal) => {
  const deadline = Date.now() + durationMs
  const run = async () => {
    while (Date.now() < deadline && !signal.aborted) { await fn() }
  }
  await Promise.all(Array.from({ length: concurrency }, () => run()))
}

export const httpRequest = (method: string, url: string, agent: https.Agent | http.Agent, timeoutMs: number, signal: AbortSignal): Promise<{ statusCode: number; body: string }> =>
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

export const downloadFull = (url: string, agent: https.Agent, timeoutMs: number, signal: AbortSignal): Promise<{ bytes: number; timeMs: number }> =>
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
