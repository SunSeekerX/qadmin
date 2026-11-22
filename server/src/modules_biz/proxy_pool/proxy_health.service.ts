import { Injectable, Logger, NotFoundException, OnModuleInit } from '@nestjs/common'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { InjectRepository } from '@nestjs/typeorm'
import { Cron } from '@nestjs/schedule'
import Redis from 'ioredis'
import { Repository } from 'typeorm'
import * as os from 'os'

import { loggedFetch } from 'src/common/http_logger'
import * as tenantContext from 'src/common/tenant_context'
import { bizError } from 'src/common/i18n/error_code'
import { aggWarn } from 'src/common/log_aggregator'
import { ProxyPoolService } from './proxy_pool.service'
import { ProxyConfig } from './proxy.entities'
import * as proxyRedisKeys from './proxy_redis_keys'
import { ProxyStaticConfig, classifyProxyError, classifyProxyErrorFromStatus } from './proxy_pool_core'

// 健康检查锁 token 需要跨实例唯一（共享 Redis 场景）
const SHARD_ID = `${os.hostname()}_${process.env.NODE_APP_INSTANCE ?? '0'}_${process.pid}`

// 健康检查结果
export interface HealthCheckResult {
  healthy: boolean
  latencyMs: number
  statusCode?: number
  error?: string
  request?: { url: string; method: string; proxy: string }
}

// 健康检查历史条目（Redis 存储结构）
export interface HealthHistoryEntry {
  time: string
  healthy: boolean
  latencyMs: number
  statusCode?: number
  error?: string
  request?: { url: string; method: string; proxy: string }
}

// 质量检测结果（不持久化，直接返给前端）
export interface QualityCheckResult {
  proxyId: number
  score: number
  grade: string
  summary: string
  exitIp: string
  exitRegion: string
  baseLatencyMs: number
  checkedAt: number
  items: QualityCheckItem[]
}

export interface QualityCheckItem {
  target: string // base_connectivity / openai / anthropic / gemini / codex
  status: 'pass' | 'warn' | 'fail'
  httpStatus?: number
  latencyMs: number
  message: string
  _errorType?: string
}

// 脱敏代理 URL（去除凭据）
const maskProxyUrl = (url: string): string => {
  try {
    const u = new URL(url)
    if (u.username) u.username = '***'
    if (u.password) u.password = '***'
    return u.toString()
  } catch (e) {
    return url
  }
}

// 简单的并发控制
const runConcurrent = async <T, R>(items: T[], fn: (item: T) => Promise<R>, concurrency: number): Promise<R[]> => {
  const results: R[] = []
  let index = 0

  const worker = async () => {
    while (index < items.length) {
      const i = index++
      results[i] = await fn(items[i])
    }
  }

  await Promise.all(Array.from({ length: Math.min(concurrency, items.length) }, () => worker()))
  return results
}

// 健康检查配置
export interface HealthCheckConfig {
  cronEnabled: boolean
}
const DEFAULT_HEALTH_CONFIG: HealthCheckConfig = { cronEnabled: true }
const HEALTH_CONFIG_KEY = 'health_check'

@Injectable()
export class ProxyHealthService implements OnModuleInit {
  private readonly logger = new Logger(ProxyHealthService.name)

  private readonly healthCheckUrl = 'https://www.google.com'
  private readonly healthCheckTimeout = 10000
  private readonly concurrency = 10
  private healthConfigs = new Map<number, HealthCheckConfig>()

  constructor(
    private proxyPoolService: ProxyPoolService,
    @InjectRedis() private redis: Redis,
    @InjectRepository(ProxyConfig) private configRepo: Repository<ProxyConfig>,
  ) {}

  async onModuleInit() {
    await this.reloadConfig()
    this.proxyPoolService.onConfigChanged(() => {
      this.reloadConfig().catch(e => this.logger.error(e instanceof Error ? `reload health config failed: ${e.message}\n${e.stack || e.message}` : String(e)))
    })
  }

  // ========== 配置管理 ==========

  getConfig(): HealthCheckConfig { return { ...DEFAULT_HEALTH_CONFIG, ...this.healthConfigs.get(tenantContext.isEnabled() ? tenantContext.getRequiredTenantId() : 0) } }

  async updateConfig(partial: Partial<HealthCheckConfig>): Promise<HealthCheckConfig> {
    const tenantId = tenantContext.isEnabled() ? tenantContext.getRequiredTenantId() : 0
    const merged = { ...this.getConfig(), ...partial }
    let row = await this.configRepo.findOne({ where: { configKey: HEALTH_CONFIG_KEY, tenantId } })
    if (row) {
      row.configJson = merged
      row.updateTime = new Date()
      await this.configRepo.save(row)
    } else {
      row = this.configRepo.create({ createTime: new Date(), updateTime: new Date(), configKey: HEALTH_CONFIG_KEY, configValue: '', description: '健康检查配置', configJson: merged, tenantId })
      await this.configRepo.save(row)
    }
    this.healthConfigs.set(tenantId, merged)
    this.logger.log(`健康检查配置已更新: ${JSON.stringify(merged)}`)
    await this.proxyPoolService.publishConfigChanged()
    return merged
  }

  async reloadConfig(): Promise<void> {
    const rows = await tenantContext.runIgnore(() => this.configRepo.find({ where: { configKey: HEALTH_CONFIG_KEY } }))
    this.healthConfigs = new Map(rows.map(row => [row.tenantId, { ...DEFAULT_HEALTH_CONFIG, ...(row.configJson as HealthCheckConfig) }]))
  }

  @Cron('0 */2 * * * *')
  async cronCheckAllProxies(): Promise<void> {
    await tenantContext.runIgnore(() => this.checkCronProxies())
  }

  private async checkCronProxies(): Promise<void> {
    // leader election: 动态 TTL 基于代理数量，确保锁不会在检查完成前过期
    const proxies = this.proxyPoolService.getEnabledProxyConfigs().filter(p => (this.healthConfigs.get(tenantContext.isEnabled() ? p.tenantId : 0) ?? DEFAULT_HEALTH_CONFIG).cronEnabled)
    const estimatedMs = Math.ceil(proxies.length / this.concurrency) * this.healthCheckTimeout + 10_000
    const lockTtlMs = Math.max(estimatedMs, 30_000)
    // 每次获取使用唯一 token，避免同 worker 旧轮次 finally 误删新锁
    const lockToken = `${SHARD_ID}:${Date.now()}`
    const acquired = await this.redis.set(proxyRedisKeys.ProxyPoolKeys.healthCheckLock, lockToken, 'PX', lockTtlMs, 'NX')
    if (!acquired) return
    try {
      await this.checkAllProxies(proxies)
    } finally {
      await this.redis.eval(proxyRedisKeys.RELEASE_LOCK_LUA, 1, proxyRedisKeys.ProxyPoolKeys.healthCheckLock, lockToken)
        .catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }
  }

  // 手动触发的全量健康检查（带分布式锁，防重复执行）
  async tryManualCheckAll(): Promise<boolean> {
    const proxies = this.proxyPoolService.getEnabledProxyConfigs()
    const estimatedMs = Math.ceil(proxies.length / this.concurrency) * this.healthCheckTimeout + 10_000
    const lockTtlMs = Math.max(estimatedMs, 30_000)
    const lockToken = `${SHARD_ID}:manual:${Date.now()}`
    const acquired = await this.redis.set(proxyRedisKeys.ProxyPoolKeys.healthCheckLock, lockToken, 'PX', lockTtlMs, 'NX')
    if (!acquired) return false
    try {
      await this.checkAllProxies()
      return true
    } finally {
      await this.redis.eval(proxyRedisKeys.RELEASE_LOCK_LUA, 1, proxyRedisKeys.ProxyPoolKeys.healthCheckLock, lockToken)
        .catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }
  }

  async checkAllProxies(proxies = this.proxyPoolService.getEnabledProxyConfigs()): Promise<void> {
    if (proxies.length === 0) return

    this.logger.log(`开始健康检查，共 ${proxies.length} 个代理`)

    const results = await runConcurrent(proxies, (proxy) => tenantContext.runWithTenant(proxy.tenantId, async () => {
      const result = await this.checkProxy(proxy)
      await this.proxyPoolService.onHealthChanged(proxy.id, result.healthy)
      await this.recordHealthCheck(proxy.id, result)
        .catch((e) => this.logger.warn(e instanceof Error ? `记录健康检查历史失败: ${e.message}\n${e.stack || e.message}` : String(e)))
      return result
    }), this.concurrency)

    const healthy = results.filter(r => r.healthy).length
    this.logger.log(`健康检查完成: 健康 ${healthy}, 不健康 ${results.length - healthy}`)
  }

  async checkProxy(proxy: ProxyStaticConfig): Promise<HealthCheckResult> {
    const start = Date.now()
    const requestCtx = { url: this.healthCheckUrl, method: 'HEAD', proxy: proxy.url }
    this.logger.debug(`检查代理 ${proxy.name} (${proxy.url})`)
    try {
      const dispatcher = this.proxyPoolService.getUndiciDispatcher(proxy.url, proxy.id)
      const response = await loggedFetch(this.healthCheckUrl, {
        method: 'HEAD',
        signal: AbortSignal.timeout(this.healthCheckTimeout),
        dispatcher,
      } as RequestInit, { label: 'ProxyHealth' })
      const latencyMs = Date.now() - start
      const healthy = response.status >= 200 && response.status < 400
      this.logger.debug(`代理 ${proxy.name} 检查完成: status=${response.status}, healthy=${healthy}, latency=${latencyMs}ms`)
      // 健康检查的 HTTP 响应就是对"代理自身可用性"的裁决（successIsTransport=true）：
      // 4xx/5xx(代理错误页/鉴权页/上游不可达) 即不健康，按状态码归类 errorType 供诊断，不被业务"收到响应=成功"推断反转
      this.proxyPoolService.recordResult(proxy.id, 'health_check', healthy, latencyMs, response.status, healthy ? undefined : classifyProxyErrorFromStatus(response.status), true)
      return { healthy, latencyMs, statusCode: response.status, request: requestCtx }
    } catch (error) {
      const latencyMs = Date.now() - start
      // [人工决策-2026-08-05 11:34:07] 走 aggWarn 折叠(通用规则「告警必须自带聚合上限」): 健康检查每 2 分钟一轮,
      // 一个长期坏掉的代理每天刷 720 行、代理多了成千上万行, 真实错误被埋。
      // sig 只留 error.message(有界的错误类型文本), 掩掉 proxy.name/url/latency 三个易变段以保证桶数有界;
      // 哪个代理坏、坏多久由 recordResult 落库的健康态与代理列表页负责呈现, 不靠日志逐行追
      aggWarn(`proxy_health_fail:${error.message}`, `代理 ${proxy.name} (${proxy.url}) 健康检查失败 [${latencyMs}ms]: ${error.message}`)
      this.logger.debug(`代理 ${proxy.name} 错误详情:`, error.stack)
      this.proxyPoolService.recordResult(proxy.id, 'health_check', false, latencyMs, undefined, classifyProxyError(undefined, error), true)
      return { healthy: false, latencyMs, error: error.message, request: requestCtx }
    }
  }

  async checkProxyById(proxyId: number): Promise<HealthCheckResult> {
    const proxy = this.proxyPoolService.getProxyConfig(proxyId)
    if (!proxy) throw new NotFoundException(`代理 ${proxyId} 不存在`)

    const result = await this.checkProxy(proxy)
    await this.proxyPoolService.onHealthChanged(proxyId, result.healthy)
    await this.recordHealthCheck(proxyId, result)
    return result
  }

  // 批量检查代理 URL（不需要先创建代理）
  async checkProxyUrls(urls: string[]): Promise<Array<{ url: string; healthy: boolean; latencyMs: number; error?: string }>> {
    this.logger.debug(`批量检查 ${urls.length} 个代理 URL`)
    return runConcurrent(urls, async (url) => {
      const start = Date.now()
      this.logger.debug(`检查 URL: ${url}`)
      try {
        const dispatcher = this.proxyPoolService.getUndiciDispatcher(url)
        const response = await loggedFetch(this.healthCheckUrl, {
          method: 'HEAD',
          signal: AbortSignal.timeout(this.healthCheckTimeout),
          dispatcher,
        } as RequestInit, { label: 'ProxyHealth' })
        const healthy = response.status >= 200 && response.status < 400
        const latencyMs = Date.now() - start
        this.logger.debug(`URL ${url} 检查完成: status=${response.status}, healthy=${healthy}, latency=${latencyMs}ms`)
        return { url, healthy, latencyMs }
      } catch (error) {
        const latencyMs = Date.now() - start
        this.logger.debug(`URL ${url} 检查失败 [${latencyMs}ms]: ${error.message}`)
        return { url, healthy: false, latencyMs, error: error.message }
      }
    }, this.concurrency)
  }

  // ========== 健康检查历史 ==========

  async recordHealthCheck(proxyId: number, result: HealthCheckResult): Promise<void> {
    const redisKey = proxyRedisKeys.ProxyPoolKeys.healthHistory(proxyId)
    const entry = JSON.stringify({
      time: new Date().toISOString(),
      healthy: result.healthy,
      latencyMs: result.latencyMs,
      statusCode: result.statusCode,
      error: result.error,
      request: result.request ? { ...result.request, proxy: maskProxyUrl(result.request.proxy) } : undefined,
    })
    const pipeline = this.redis.pipeline()
    pipeline.lpush(redisKey, entry)
    pipeline.ltrim(redisKey, 0, proxyRedisKeys.ProxyPoolKeyLimits.HEALTH_HISTORY_MAX - 1)
    pipeline.expire(redisKey, proxyRedisKeys.ProxyPoolKeyTTL.HEALTH_HISTORY)
    await pipeline.exec()
  }

  async getHealthHistory(proxyId: number): Promise<HealthHistoryEntry[]> {
    if (!this.proxyPoolService.getProxyConfig(proxyId)) throw bizError('NOT_FOUND')
    const redisKey = proxyRedisKeys.ProxyPoolKeys.healthHistory(proxyId)
    const list = await this.redis.lrange(redisKey, 0, -1)
    return list
      .map((item) => {
        try {
          return JSON.parse(item)
        } catch (e) {
          this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
          return null
        }
      })
      .filter((item) => item?.time)
  }

  async clearHealthHistory(proxyId: number): Promise<void> {
    if (!this.proxyPoolService.getProxyConfig(proxyId)) throw bizError('NOT_FOUND')
    await this.redis.del(proxyRedisKeys.ProxyPoolKeys.healthHistory(proxyId))
  }

  // ========== 代理质量检测 ==========

  async checkProxyQuality(proxyId: number): Promise<QualityCheckResult> {
    const proxy = this.proxyPoolService.getProxyConfig(proxyId)
    if (!proxy) throw new NotFoundException(`代理 ${proxyId} 不存在`)

    this.logger.log(`开始质量检测: 代理 ${proxyId} (${proxy.name})`)
    const dispatcher = this.proxyPoolService.getUndiciDispatcher(proxy.url, proxy.id)
    const fetchOpts = { signal: AbortSignal.timeout(10_000), dispatcher } as RequestInit

    const items: QualityCheckItem[] = []
    let exitIp = ''
    let exitRegion = ''
    let baseLatencyMs = 0

    // 1. 基础连通性检测（必须先跑，获取出口 IP）
    const baseItem = await this.checkQualityTarget('base_connectivity', async () => {
      const start = Date.now()
      try {
        const res = await loggedFetch('http://ip-api.com/json/?fields=query,country,regionName', { ...fetchOpts, signal: AbortSignal.timeout(8_000) }, { label: 'ProxyQuality' })
        const latency = Date.now() - start
        const data = res.ok ? await res.json() : null
        if (res.status === 200 && data?.query) {
          exitIp = data.query
          exitRegion = [data.country, data.regionName].filter(Boolean).join(' / ')
          baseLatencyMs = latency
          return { status: 'pass' as const, httpStatus: 200, latencyMs: latency, message: `出口 IP: ${exitIp}` }
        }
        return { status: 'fail' as const, httpStatus: res.status, latencyMs: latency, message: `意外状态码 ${res.status}` }
      } catch (e) {
        // fallback httpbin
        const start2 = Date.now()
        const res2 = await loggedFetch('https://httpbin.org/ip', { ...fetchOpts, signal: AbortSignal.timeout(8_000) }, { label: 'ProxyQuality' })
        const latency2 = Date.now() - start2
        const data2 = res2.ok ? await res2.json() : null
        if (res2.status === 200 && data2?.origin) {
          exitIp = data2.origin
          baseLatencyMs = latency2
          return { status: 'pass' as const, httpStatus: 200, latencyMs: latency2, message: `出口 IP: ${exitIp} (httpbin)` }
        }
        return { status: 'fail' as const, httpStatus: res2.status, latencyMs: latency2, message: '无法获取出口 IP' }
      }
    })
    items.push(baseItem)
    this.logger.log(`质量检测 ${proxy.name}: 基础连通性 ${baseItem.status}${exitIp ? ` (${exitIp})` : ''}, 开始并行检测上游...`)

    // 2-5. 上游检测并行
    const upstreamItems = await Promise.all([
      this.checkQualityTarget('openai', async () => {
        const start = Date.now()
        const res = await loggedFetch('https://api.openai.com/v1/models', { ...fetchOpts }, { label: 'ProxyQuality' })
        return this.judgeUpstream(res.status, Date.now() - start, [200, 401])
      }),
      this.checkQualityTarget('anthropic', async () => {
        const start = Date.now()
        const res = await loggedFetch('https://api.anthropic.com/v1/messages', { ...fetchOpts }, { label: 'ProxyQuality' })
        return this.judgeUpstream(res.status, Date.now() - start, [401, 405, 400])
      }),
      this.checkQualityTarget('gemini', async () => {
        const start = Date.now()
        const res = await loggedFetch('https://generativelanguage.googleapis.com/$discovery/rest', { ...fetchOpts }, { label: 'ProxyQuality' })
        return this.judgeUpstream(res.status, Date.now() - start, [200])
      }),
      this.checkQualityTarget('codex', async () => {
        const start = Date.now()
        const res = await loggedFetch('https://codex.openai.com/v1/responses', { method: 'POST', body: '{}', headers: { 'content-type': 'application/json' }, ...fetchOpts }, { label: 'ProxyQuality' })
        return this.judgeUpstream(res.status, Date.now() - start, [401])
      }),
    ])
    items.push(...upstreamItems)

    // 计算总分和等级
    let score = 100
    for (const item of items) {
      if (item.status === 'warn') score -= 10
      if (item.status === 'fail') score -= 22
    }
    score = Math.max(0, score)

    let grade = 'F'
    if (score >= 90) grade = 'A'
    else if (score >= 75) grade = 'B'
    else if (score >= 60) grade = 'C'
    else if (score >= 40) grade = 'D'

    const passCount = items.filter(i => i.status === 'pass').length
    const warnCount = items.filter(i => i.status === 'warn').length
    const failCount = items.filter(i => i.status === 'fail').length
    this.logger.log(`质量检测完成 ${proxy.name}: ${grade}(${score}分) pass=${passCount} warn=${warnCount} fail=${failCount}`)

    // 按检测项记录代理使用统计（只有 pass 算成功，warn/fail 都算失败）
    // 质量检测同 health_check：探测结果即对代理自身的裁决（successIsTransport=true），warn/fail 即便带 httpStatus 也算代理失败，
    // 按状态码/错误归类供诊断，不被业务"收到响应=成功"推断反转
    for (const item of items) {
      const ctx = `quality_${item.target}`
      const success = item.status === 'pass'
      const errorType = success ? undefined : ((item as any)._errorType || classifyProxyErrorFromStatus(item.httpStatus))
      this.proxyPoolService.recordResult(proxyId, ctx, success, item.latencyMs, item.httpStatus, errorType, true)
    }

    return {
      proxyId,
      score,
      grade,
      summary: `通过 ${passCount} 项，告警 ${warnCount} 项，失败 ${failCount} 项`,
      exitIp,
      exitRegion,
      baseLatencyMs,
      checkedAt: Date.now(),
      items,
    }
  }

  // 单项检测包装（捕获异常，保留耗时和错误类型）
  private async checkQualityTarget(target: string, fn: () => Promise<Omit<QualityCheckItem, 'target'>>): Promise<QualityCheckItem> {
    const start = Date.now()
    try {
      const result = await fn()
      return { target, ...result }
    } catch (err: any) {
      return { target, status: 'fail', latencyMs: Date.now() - start, message: err.message?.slice(0, 200), _errorType: classifyProxyError(undefined, err) }
    }
  }

  // 上游状态码判定
  private judgeUpstream(httpStatus: number, latencyMs: number, allowedStatuses: number[]): Omit<QualityCheckItem, 'target'> {
    if (httpStatus === 403) {
      return { status: 'fail', httpStatus, latencyMs, message: 'IP 被封禁' }
    }
    if (httpStatus === 429) {
      return { status: 'warn', httpStatus, latencyMs, message: '被限流 (429)' }
    }
    if (allowedStatuses.includes(httpStatus)) {
      const status = (httpStatus >= 200 && httpStatus < 300) ? 'pass' as const : 'warn' as const
      return { status, httpStatus, latencyMs, message: status === 'pass' ? '正常' : `可达 (${httpStatus})` }
    }
    return { status: 'fail', httpStatus, latencyMs, message: `非预期状态码 ${httpStatus}` }
  }
}
