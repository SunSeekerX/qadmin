// 代理池核心 — 纯函数 + 纯数据结构，无 DI 依赖

import { TransportConfig, ProxyStaticConfig, ReadonlyProxy, CircuitState, ProxySwitchLogEntry } from 'src/modules_biz_shared/proxy_pool'
export { TransportConfig, ProxyStaticConfig, ReadonlyProxy, CircuitState, ProxySwitchLogEntry }
export { validateContextKey, classifyProxyError, classifyProxyErrorFromStatus } from 'src/modules_biz_shared/proxy_pool'

export const DEFAULT_TRANSPORT_CONFIG: Required<TransportConfig> = {
  tcpNoDelay: true,
  tcpKeepAlive: true,
  tcpKeepAliveInitialDelay: 30_000,
  connections: 240,
  pipelining: 1,
  allowH2: false, // 默认纯 HTTP/1.1（pipelining:1 下 h2 多路复用用不上）；需 h2 的代理在管理端 per-proxy 配 allowH2:true + pipelining>1 覆盖

  keepAliveTimeout: 90_000,
  keepAliveMaxTimeout: 600_000,
  headersTimeout: 120_000,
  bodyTimeout: 600_000,
  socksTimeout: 10_000,
  maxCachedSessions: 100,
  tlsFingerprintProfileId: 0,
  socksTlsVerify: false,
}

// 三级配置合并: global ← group ← proxy, null/undefined 字段跳过
export const resolveTransportConfig = (
  global?: TransportConfig,
  group?: TransportConfig,
  proxy?: TransportConfig,
): Required<TransportConfig> => {
  const filterDefined = (obj?: TransportConfig): Partial<TransportConfig> => {
    if (!obj) return {}
    const result: Record<string, unknown> = {}
    for (const [k, v] of Object.entries(obj)) {
      if (v !== null && v !== undefined) result[k] = v
    }
    return result as Partial<TransportConfig>
  }
  return { ...DEFAULT_TRANSPORT_CONFIG, ...filterDefined(global), ...filterDefined(group), ...filterDefined(proxy) }
}

// 配置 hash（agent 缓存命中判断用）
export const computeTransportConfigHash = (config: Required<TransportConfig>): string => {
  const keys = Object.keys(config).sort() as (keyof TransportConfig)[]
  const parts: string[] = []
  for (const k of keys) parts.push(`${k}:${config[k]}`)
  return parts.join('|')
}

// ========== 内部类型定义 ==========

// 带权重的代理（路由表构建用）
export interface WeightedProxy {
  id: number
  url: string
  weight: number
  isHealthy: boolean
  groupIds: number[]
  tier: number
  softConcurrencyLimit: number
  hardConcurrencyLimit: number
  avgLatencyMs: number
  successRate: number
  circuitState: CircuitState
}

// 路由条目（预计算，查询时直接用）
export interface RouteEntry {
  proxies: WeightedProxy[]   // 按权重降序
  aliasTable: AliasTable     // O(1) 加权随机
}

// ========== 熔断器 ==========

export class CircuitBreaker {
  state: CircuitState = 'closed'
  failureCount = 0
  lastFailureTime = 0
  openedAt = 0
  probeInFlight = false // half_open 时是否已有探测请求在飞

  // 10s 窗口内失败 >= threshold 次触发断开
  private readonly failureThreshold = 5
  private readonly failureWindowMs = 10_000
  // 冷却 30s 后进入半开
  private readonly cooldownMs = 30_000

  recordSuccess(): void {
    if (this.state === 'half_open') {
      this.state = 'closed'
      this.probeInFlight = false
    }
    this.failureCount = 0
  }

  recordFailure(): void {
    const now = Date.now()
    // 超出窗口重置计数
    if (now - this.lastFailureTime > this.failureWindowMs) {
      this.failureCount = 0
    }
    this.failureCount++
    this.lastFailureTime = now

    if (this.state === 'half_open') {
      this.state = 'open'
      this.openedAt = now
      this.probeInFlight = false
      return
    }
    if (this.state === 'closed' && this.failureCount >= this.failureThreshold) {
      this.state = 'open'
      this.openedAt = now
    }
  }

  // 检查是否应该从 open 转为 half_open
  checkHalfOpen(): boolean {
    if (this.state === 'open' && Date.now() - this.openedAt >= this.cooldownMs) {
      this.state = 'half_open'
      this.probeInFlight = false
      return true
    }
    return false
  }

  // 尝试获取探测权（half_open 时只允许 1 个请求通过）
  tryAcquireProbe(): boolean {
    if (this.state !== 'half_open') return false
    if (this.probeInFlight) return false
    this.probeInFlight = true
    return true
  }

  isAvailable(): boolean {
    if (this.state === 'closed') return true
    if (this.state === 'half_open') return !this.probeInFlight
    // state === 'open'
    this.checkHalfOpen()
    return (this.state as CircuitState) === 'half_open' && !this.probeInFlight
  }

  // 序列化（写 Redis 用）
  serialize(): { state: CircuitState; fc: number; lft: number; oat: number; pif: boolean } {
    return { state: this.state, fc: this.failureCount, lft: this.lastFailureTime, oat: this.openedAt, pif: this.probeInFlight }
  }

  // 反序列化（从 Redis 恢复）
  static deserialize(data: { state: CircuitState; fc: number; lft: number; oat: number; pif?: boolean }): CircuitBreaker {
    const cb = new CircuitBreaker()
    cb.state = data.state
    cb.failureCount = data.fc
    cb.lastFailureTime = data.lft
    cb.openedAt = data.oat
    cb.probeInFlight = data.pif ?? false
    return cb
  }
}

// ========== 慢启动 ==========

export class SlowStart {
  private startTime = 0
  private active = false

  // 60s 从 10% 线性增长到 100%
  private readonly durationMs = 60_000
  private readonly minFactor = 0.1

  start(): void {
    this.startTime = Date.now()
    this.active = true
  }

  getFactor(): number {
    if (!this.active) return 1.0
    const elapsed = Date.now() - this.startTime
    if (elapsed >= this.durationMs) {
      this.active = false
      return 1.0
    }
    return this.minFactor + (1.0 - this.minFactor) * (elapsed / this.durationMs)
  }

  isActive(): boolean {
    if (!this.active) return false
    // 不在这里清理 active，让 getFactor() 在返回 1.0 时清理
    // 这样最后一个周期 isActive()=true, getFactor()=1.0, 权重被正确重算
    return true
  }

  // 序列化
  serialize(): { st: number; a: boolean } {
    return { st: this.startTime, a: this.active }
  }

  static deserialize(data: { st: number; a: boolean }): SlowStart {
    const ss = new SlowStart()
    ss.startTime = data.st
    ss.active = data.a
    return ss
  }
}

// ========== 滑动窗口 ==========

interface WindowBucket {
  requests: number
  successes: number
  totalLatency: number
  maxLatency: number
  timestamp: number     // bucket 起始时间
}

export class SlidingWindow {
  private buckets: WindowBucket[]
  private readonly bucketCount: number
  private readonly bucketDurationMs: number
  private currentIndex = 0

  // windowDurationMs: 窗口总时长, bucketCount: bucket 数量
  constructor(windowDurationMs: number, bucketCount: number = 60) {
    this.bucketCount = bucketCount
    this.bucketDurationMs = windowDurationMs / bucketCount
    this.buckets = Array.from({ length: bucketCount }, () => ({
      requests: 0, successes: 0, totalLatency: 0, maxLatency: 0, timestamp: 0,
    }))
  }

  private getCurrentBucket(): WindowBucket {
    const now = Date.now()
    const bucketTime = Math.floor(now / this.bucketDurationMs) * this.bucketDurationMs
    const idx = Math.floor(now / this.bucketDurationMs) % this.bucketCount

    if (this.buckets[idx].timestamp !== bucketTime) {
      // 新 bucket，重置
      this.buckets[idx] = { requests: 0, successes: 0, totalLatency: 0, maxLatency: 0, timestamp: bucketTime }
    }
    this.currentIndex = idx
    return this.buckets[idx]
  }

  record(success: boolean, latencyMs: number): void {
    const bucket = this.getCurrentBucket()
    bucket.requests++
    if (success) bucket.successes++
    bucket.totalLatency += latencyMs
    if (latencyMs > bucket.maxLatency) bucket.maxLatency = latencyMs
  }

  // 获取窗口内有效 bucket 的聚合数据
  getStats(): { requests: number; successes: number; avgLatency: number; p99Latency: number; successRate: number } {
    const now = Date.now()
    const windowStart = now - this.bucketCount * this.bucketDurationMs
    let requests = 0
    let successes = 0
    let totalLatency = 0
    let maxLatency = 0

    for (const bucket of this.buckets) {
      if (bucket.timestamp >= windowStart && bucket.requests > 0) {
        requests += bucket.requests
        successes += bucket.successes
        totalLatency += bucket.totalLatency
        if (bucket.maxLatency > maxLatency) maxLatency = bucket.maxLatency
      }
    }

    return {
      requests,
      successes,
      avgLatency: requests > 0 ? Math.round(totalLatency / requests) : 0,
      p99Latency: maxLatency, // 简化：用 bucket 级 max 近似 P99
      successRate: requests > 0 ? successes / requests : 1.0,
    }
  }

  // 序列化（写 Redis 用）
  serialize(): { b: Array<{ r: number; s: number; tl: number; ml: number; ts: number }>; bd: number } {
    return {
      b: this.buckets.map(b => ({ r: b.requests, s: b.successes, tl: b.totalLatency, ml: b.maxLatency, ts: b.timestamp })),
      bd: this.bucketDurationMs,
    }
  }

  static deserialize(data: { b: Array<{ r: number; s: number; tl: number; ml: number; ts: number }>; bd: number }, windowDurationMs: number): SlidingWindow {
    const bucketCount = data.b.length
    const sw = new SlidingWindow(windowDurationMs, bucketCount)
    for (let i = 0; i < bucketCount; i++) {
      const d = data.b[i]
      sw.buckets[i] = { requests: d.r, successes: d.s, totalLatency: d.tl, maxLatency: d.ml, timestamp: d.ts }
    }
    return sw
  }
}

// ========== 代理运行时状态（per proxyId:contextKey） ==========

export class ProxyRuntimeState {
  window1m: SlidingWindow
  window5m: SlidingWindow
  window15m: SlidingWindow
  circuitBreaker: CircuitBreaker
  slowStart: SlowStart
  weight = 0            // 当前动态权重
  lastActive = 0        // 最后活跃时间（跨 Worker 分片过滤用）

  constructor(public readonly proxyId: number, public readonly contextKey: string) {
    this.window1m = new SlidingWindow(60_000)
    this.window5m = new SlidingWindow(300_000)
    this.window15m = new SlidingWindow(900_000)
    this.circuitBreaker = new CircuitBreaker()
    this.slowStart = new SlowStart()
  }

  // transportOk 由 recordResult 统一裁决（业务流量看是否收到响应；健康探测看 success），此处只负责记录。
  // [人工决策-2026-05-31 01:32:24] 代理只负责连接：业务错误归业务侧，原先 4xx/5xx 计入熔断 + 403/429 双倍计数已废弃。
  record(transportOk: boolean, latencyMs: number, errorType?: string): void {
    this.lastActive = Date.now()

    // GOAWAY 是正常 HTTP/2 连接关闭，不计入任何统计
    if (!transportOk && errorType === 'goaway') {
      // half_open 时释放 probe 标记，让下次请求重新探测
      if (this.circuitBreaker.state === 'half_open') {
        this.circuitBreaker.probeInFlight = false
      }
      return
    }

    this.window1m.record(transportOk, latencyMs)
    this.window5m.record(transportOk, latencyMs)
    this.window15m.record(transportOk, latencyMs)

    if (transportOk) {
      this.circuitBreaker.recordSuccess()
    } else {
      this.circuitBreaker.recordFailure()
    }
  }

  // 序列化（写 Redis 用）
  serialize(): string {
    return JSON.stringify({
      w1: this.window1m.serialize(),
      w5: this.window5m.serialize(),
      w15: this.window15m.serialize(),
      cb: this.circuitBreaker.serialize(),
      ss: this.slowStart.serialize(),
      wt: this.weight,
      la: this.lastActive,
    })
  }

  static deserialize(proxyId: number, contextKey: string, json: string): ProxyRuntimeState {
    const data = JSON.parse(json)
    const state = new ProxyRuntimeState(proxyId, contextKey)
    state.window1m = SlidingWindow.deserialize(data.w1, 60_000)
    state.window5m = SlidingWindow.deserialize(data.w5, 300_000)
    state.window15m = SlidingWindow.deserialize(data.w15, 900_000)
    state.circuitBreaker = CircuitBreaker.deserialize(data.cb)
    state.slowStart = SlowStart.deserialize(data.ss)
    state.weight = data.wt
    state.lastActive = data.la ?? 0
    return state
  }
}

// ========== 跨 Worker 分片聚合 ==========

export interface AggregatedStats {
  requests1m: number; successRate1m: number; p99Latency1m: number
  requests5m: number; successRate5m: number
}

export const aggregateShardStats = (states: ProxyRuntimeState[]): AggregatedStats => {
  let requests1m = 0, successes1m = 0, maxP99Latency1m = 0, requests5m = 0, successes5m = 0
  for (const state of states) {
    const stats1m = state.window1m.getStats()
    requests1m += stats1m.requests; successes1m += stats1m.successes
    maxP99Latency1m = Math.max(maxP99Latency1m, stats1m.p99Latency)
    const stats5m = state.window5m.getStats()
    requests5m += stats5m.requests; successes5m += stats5m.successes
  }
  return {
    requests1m, successRate1m: requests1m > 0 ? successes1m / requests1m : 1.0,
    p99Latency1m: maxP99Latency1m,
    requests5m, successRate5m: requests5m > 0 ? successes5m / requests5m : 1.0,
  }
}

// ========== 动态权重计算 ==========

// healthFactor: 连续成功 → 1.0 | 偶尔失败 → 0.7 | 频繁失败 → 0.3 | 完全不可用 → 0
export const computeHealthFactor = (successRate1m: number): number => {
  if (successRate1m >= 0.99) return 1.0
  if (successRate1m >= 0.95) return 0.8
  if (successRate1m >= 0.90) return 0.7
  if (successRate1m >= 0.80) return 0.5
  if (successRate1m >= 0.50) return 0.3
  return 0
}

// latencyFactor: P99 < 200ms → 1.0 | P99 500ms → 0.6 | P99 > 1s → 0.3
export const computeLatencyFactor = (p99Ms: number): number => {
  if (p99Ms <= 0) return 1.0 // 无数据
  if (p99Ms <= 200) return 1.0
  if (p99Ms <= 500) return 0.8
  if (p99Ms <= 1000) return 0.6
  if (p99Ms <= 3000) return 0.3
  return 0.1
}

// successRateFactor: >99% → 1.0 | 95% → 0.8 | <90% → 0.5
export const computeSuccessRateFactor = (rate5m: number): number => {
  if (rate5m >= 0.99) return 1.0
  if (rate5m >= 0.95) return 0.8
  if (rate5m >= 0.90) return 0.6
  if (rate5m >= 0.80) return 0.5
  return 0.3
}

export const computeDynamicWeight = (
  baseWeight: number,
  state: ProxyRuntimeState,
  aggregated?: AggregatedStats,
): number => {
  // 熔断器断开 → weight = 0
  if (state.circuitBreaker.state === 'open') {
    state.circuitBreaker.checkHalfOpen()
    if (state.circuitBreaker.state === 'open') return 0
  }

  // 半开状态：只允许 1 个探测请求，给极低权重
  if (state.circuitBreaker.state === 'half_open') {
    // 已有探测在飞 → 不再放入路由
    if (state.circuitBreaker.probeInFlight) return 0
    // 给权重 1，让 Alias Table 有极低概率命中
    return 1
  }

  // 统计来源：有聚合数据用聚合（跨 Worker 全局视图），否则用本地窗口
  const stats1m = aggregated
    ? { requests: aggregated.requests1m, successRate: aggregated.successRate1m, p99Latency: aggregated.p99Latency1m }
    : state.window1m.getStats()
  const stats5m = aggregated
    ? { requests: aggregated.requests5m, successRate: aggregated.successRate5m }
    : state.window5m.getStats()

  // 无数据时返回 baseWeight（新代理或新 context）
  if (stats5m.requests === 0 && stats1m.requests === 0) {
    return Math.round(baseWeight * state.slowStart.getFactor())
  }

  const healthFactor = stats1m.requests > 0 ? computeHealthFactor(stats1m.successRate) : 1.0
  const latencyFactor = stats1m.requests > 0 ? computeLatencyFactor(stats1m.p99Latency) : 1.0
  const successRateFactor = stats5m.requests > 0 ? computeSuccessRateFactor(stats5m.successRate) : 1.0
  const slowStartFactor = state.slowStart.getFactor()

  const weight = Math.round(baseWeight * healthFactor * latencyFactor * successRateFactor * slowStartFactor)
  return Math.max(0, Math.min(100, weight))
}

// ========== Alias Table (Vose's Alias Method) ==========

export class AliasTable {
  private readonly prob: Float64Array
  private readonly alias: Int32Array
  private readonly n: number
  private readonly items: WeightedProxy[]

  constructor(items: WeightedProxy[]) {
    this.items = items
    this.n = items.length

    if (this.n === 0) {
      this.prob = new Float64Array(0)
      this.alias = new Int32Array(0)
      return
    }

    const totalWeight = items.reduce((sum, p) => sum + p.weight, 0)
    if (totalWeight <= 0) {
      // 所有权重为 0，均匀分布
      this.prob = new Float64Array(this.n).fill(1.0)
      this.alias = new Int32Array(this.n).fill(0)
      return
    }

    // 归一化为 n * p_i
    const scaled = items.map(p => (p.weight / totalWeight) * this.n)

    this.prob = new Float64Array(this.n)
    this.alias = new Int32Array(this.n)

    // Vose's algorithm
    const small: number[] = []
    const large: number[] = []

    for (let i = 0; i < this.n; i++) {
      if (scaled[i] < 1.0) small.push(i)
      else large.push(i)
    }

    while (small.length > 0 && large.length > 0) {
      const s = small.pop()!
      const l = large.pop()!
      this.prob[s] = scaled[s]
      this.alias[s] = l
      scaled[l] = scaled[l] + scaled[s] - 1.0
      if (scaled[l] < 1.0) small.push(l)
      else large.push(l)
    }

    // 浮点误差兜底
    while (large.length > 0) this.prob[large.pop()!] = 1.0
    while (small.length > 0) this.prob[small.pop()!] = 1.0
  }

  // O(1) 加权随机抽样
  sample(): WeightedProxy | null {
    if (this.n === 0) return null
    const i = Math.floor(Math.random() * this.n)
    return Math.random() < this.prob[i] ? this.items[i] : this.items[this.alias[i]]
  }
}

// ========== 路由表构建 ==========

export const buildRouteEntry = (proxies: WeightedProxy[]): RouteEntry => {
  // 按权重降序排列
  const sorted = [...proxies].sort((a, b) => b.weight - a.weight)
  return {
    proxies: sorted,
    aliasTable: new AliasTable(sorted),
  }
}

// 从静态配置 + 运行时状态构建 ReadonlyProxy
export const buildReadonlyProxy = (config: ProxyStaticConfig, state?: ProxyRuntimeState): ReadonlyProxy => {
  if (!state) {
    return {
      id: config.id,
      url: config.url,
      isHealthy: config.isHealthy,
      weight: config.baseWeight,
      avgLatencyMs: 0,
      successRate: 1.0,
      groupIds: config.groupIds,
      tier: config.tier,
      softConcurrencyLimit: config.softConcurrencyLimit,
      hardConcurrencyLimit: config.hardConcurrencyLimit,
      circuitState: 'closed',
    }
  }

  const stats5m = state.window5m.getStats()
  return {
    id: config.id,
    url: config.url,
    isHealthy: config.isHealthy,
    weight: state.weight,
    avgLatencyMs: stats5m.avgLatency,
    successRate: stats5m.successRate,
    groupIds: config.groupIds,
    tier: config.tier,
    softConcurrencyLimit: config.softConcurrencyLimit,
    hardConcurrencyLimit: config.hardConcurrencyLimit,
    circuitState: state.circuitBreaker.state,
  }
}

// 从静态配置 + 运行时状态构建 WeightedProxy
export const buildWeightedProxy = (config: ProxyStaticConfig, state?: ProxyRuntimeState): WeightedProxy => {
  const readonly = buildReadonlyProxy(config, state)
  return {
    id: readonly.id,
    url: readonly.url,
    weight: readonly.weight,
    isHealthy: readonly.isHealthy,
    groupIds: readonly.groupIds,
    tier: readonly.tier,
    softConcurrencyLimit: readonly.softConcurrencyLimit,
    hardConcurrencyLimit: readonly.hardConcurrencyLimit,
    avgLatencyMs: readonly.avgLatencyMs,
    successRate: readonly.successRate,
    circuitState: readonly.circuitState,
  }
}

// 请求日志 ring buffer 条目（短字段名，减少内存占用）
export interface ProxyRequestLogEntry {
  t: number       // timestamp ms
  pid: number     // proxy_id
  ctx: string     // context_key
  ok: number      // 1=success 0=fail
  ms: number      // latency_ms
  et: string      // error_type
}
