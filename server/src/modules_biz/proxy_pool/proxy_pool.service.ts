import { Injectable, Logger, OnModuleInit, OnApplicationShutdown } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Cron } from '@nestjs/schedule'
import { Repository, In, Like } from 'typeorm'
import Redis from 'ioredis'
import { HttpsProxyAgent } from 'https-proxy-agent'
import { SocksProxyAgent } from 'socks-proxy-agent'
import { ProxyAgent as UndiciProxyAgent, Agent as UndiciAgent, buildConnector } from 'undici'
import { SocksClient } from 'socks'
import * as os from 'os'
import * as https from 'https'

import { WORKER_ID } from 'src/common/worker'
import { parseBizTime } from 'src/common/env'
import * as tenantContext from 'src/common/tenant_context'
import { bizError } from 'src/common/i18n/error_code'
import { attachRedisConnLog } from 'src/common/redis_conn_log'
import { DistributedLockService } from 'src/shared/distributed_lock.service'
import * as proxyPool from './shared'
import * as proxyEntities from './proxy.entities'
import * as proxyDtos from './proxy.dto'
import * as proxyRedisKeys from './proxy_redis_keys'
import * as proxyPoolCore from './proxy_pool_core'
import { ProxyStatsChService } from './proxy_stats_ch.service'
import { TlsFingerprintService } from './tls_fingerprint.service'

// proxy_pool 专用分片 ID：跨实例全局唯一（hostname 区分实例）
// 全局 WORKER_ID 仅保证单机 PM2 唯一，stats Hash field 需要跨实例唯一
const SHARD_ID = `${os.hostname()}_${process.env.NODE_APP_INSTANCE ?? '0'}_${process.pid}`

@Injectable()
export class ProxyPoolService extends proxyPool.AbstractProxyPoolService implements OnModuleInit, OnApplicationShutdown {
  private readonly logger = new Logger(ProxyPoolService.name)

  // ========== L1 内存缓存 ==========
  private proxyConfigs = new Map<number, proxyPool.ProxyStaticConfig>()
  private tenantProxyIds = new Map<number, Set<number>>()
  private tenantGroupIds = new Map<number, Set<number>>()
  private proxyStateKeys = new Map<number, Set<string>>()
  private groupRouteKeys = new Map<number, Set<string>>()
  private routeTable = new Map<string, proxyPoolCore.RouteEntry>()           // "groupId:contextKey"
  private fallbackTable = new Map<number, proxyPoolCore.RouteEntry>()        // groupId
  private proxyStates = new Map<string, proxyPoolCore.ProxyRuntimeState>()   // "proxyId:contextKey"
  private localVersion = 0
  private statsDirty = new Set<string>()                       // "proxyId:contextKey"

  // 分组→代理ID缓存（从 Redis/MySQL 加载）
  private groupProxyIds = new Map<number, Set<number>>()
  // 分组配置缓存
  private groupConfigs = new Map<number, { id: number; tenantId: number; name: string; status: number; transportConfig?: proxyPool.TransportConfig }>()

  // 传输层配置缓存（三级: 全局 / 分组 / 代理）
  private tenantTransportConfigs = new Map<number, proxyPool.TransportConfig>()
  private groupTransportConfigs = new Map<number, proxyPool.TransportConfig>()
  private proxyTransportConfigs = new Map<number, proxyPool.TransportConfig>()

  // Agent 缓存 (key = "proxyId:groupId", value 含 configHash 用于失效判断)
  private agentCache = new Map<string, { agent: HttpsProxyAgent<string> | SocksProxyAgent | https.Agent; configHash: string }>()
  private undiciDispatcherCache = new Map<string, { dispatcher: UndiciProxyAgent | UndiciAgent; configHash: string }>()

  // 配置变更回调（远程 worker 收到 pub/sub 后触发，用于其他 service 搭车同步）
  private configChangedCallbacks: (() => void)[] = []

  // 同步锁
  private isSyncingRedis = false

  // Pub/Sub 订阅连接
  private subRedis: Redis | null = null

  // ========== ClickHouse 统计 buffer ==========
  private requestLogRing: proxyPoolCore.ProxyRequestLogEntry[] = []
  private readonly REQUEST_LOG_RING_LIMIT = 50_000
  private switchLogBuffer: proxyPool.ProxySwitchLogEntry[] = []
  private readonly SWITCH_LOG_BUFFER_LIMIT = 5_000
  private isFlushingCh = false
  // MySQL 增量累加器 (proxyId → { requests, successes, totalLatencyMs })
  private mysqlDelta = new Map<number, { requests: number; successes: number; totalLatencyMs: number }>()

  constructor(
    @InjectRepository(proxyEntities.ProxyPool) private proxyRepo: Repository<proxyEntities.ProxyPool>,
    @InjectRepository(proxyEntities.ProxyGroup) private groupRepo: Repository<proxyEntities.ProxyGroup>,
    @InjectRepository(proxyEntities.ProxyGroupRel) private relRepo: Repository<proxyEntities.ProxyGroupRel>,
    @InjectRepository(proxyEntities.ProxyConfig) private configRepo: Repository<proxyEntities.ProxyConfig>,
    @InjectRedis() private redis: Redis,
    private proxyStatsChService: ProxyStatsChService,
    private lockService: DistributedLockService,
    private tlsFingerprintService: TlsFingerprintService,
  ) { super() }

  private tenantWhere(): { tenantId?: number } {
    if (!tenantContext.isEnabled() || tenantContext.isIgnore()) return {}
    return { tenantId: tenantContext.getRequiredTenantId() }
  }

  private canAccessTenant(tenantId = 0): boolean {
    const current = this.tenantWhere().tenantId
    return current === undefined || current === tenantId
  }

  private addIndex<K, V>(index: Map<K, Set<V>>, key: K, value: V): void {
    let values = index.get(key)
    if (!values) index.set(key, values = new Set())
    values.add(value)
  }

  private setProxyConfig(id: number, config: proxyPool.ProxyStaticConfig): void {
    const old = this.proxyConfigs.get(id)
    if (old) this.tenantProxyIds.get(old.tenantId)?.delete(id)
    this.proxyConfigs.set(id, config)
    this.addIndex(this.tenantProxyIds, config.tenantId, id)
  }

  private setGroupConfig(group: { id: number; tenantId: number; name: string; status: number; transportConfig?: proxyPool.TransportConfig }): void {
    const old = this.groupConfigs.get(group.id)
    if (old) this.tenantGroupIds.get(old.tenantId)?.delete(group.id)
    this.groupConfigs.set(group.id, group)
    this.addIndex(this.tenantGroupIds, group.tenantId, group.id)
  }

  private setProxyState(key: string, state: proxyPoolCore.ProxyRuntimeState): void {
    this.proxyStates.set(key, state)
    this.addIndex(this.proxyStateKeys, state.proxyId, key)
  }

  private deleteProxyState(key: string): void {
    const state = this.proxyStates.get(key)
    if (state) this.proxyStateKeys.get(state.proxyId)?.delete(key)
    this.proxyStates.delete(key)
  }

  private async findGroupById(id: number): Promise<proxyEntities.ProxyGroup> {
    const group = await this.groupRepo.findOneBy({ id, ...this.tenantWhere() })
    if (!group) throw bizError('NOT_FOUND')
    return group
  }

  private async validateProxyReferences(dto: proxyDtos.CreateProxyDto | proxyDtos.UpdateProxyDto): Promise<void> {
    if (dto.backupProxyId) await this.findById(dto.backupProxyId)
    const profileId = dto.transportConfig?.tlsFingerprintProfileId
    if (profileId && profileId > 0 && !(await this.tlsFingerprintService.findById(profileId))) throw bizError('NOT_FOUND')
  }

  async onModuleInit() {
    await this.loadFromDatabase()
    await this.loadGlobalTransportConfig()
    await this.ensureRedisState()
    await this.restoreRuntimeStates()
    this.rebuildAllRouteTables()
    this.subscribePubSub()
    this.logger.log(`代理池初始化完成: ${this.proxyConfigs.size} 个代理, ${this.groupConfigs.size} 个分组, ${this.proxyStates.size} 个运行态, routeTable ${this.routeTable.size} 条, fallbackTable ${this.fallbackTable.size} 条`)
  }

  async onApplicationShutdown(signal: string) {
    this.logger.log(`收到 ${signal} 信号，执行最后一次统计同步...`)
    await this.syncStatsToRedis()
    await this.drainClickHouseSync()
    await this.flushMysqlDelta().catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    this.invalidateAllAgents()
    this.subRedis?.disconnect()
    this.logger.log('统计同步完成')
  }

  // ========== 初始化 ==========

  private async loadFromDatabase(): Promise<void> {
    const [proxies, groups, rels] = await Promise.all([
      this.proxyRepo.find(),
      this.groupRepo.find({ order: { sort: 'ASC', id: 'ASC' } }),
      this.relRepo.find(),
    ])

    this.proxyConfigs.clear()
    this.tenantProxyIds.clear()
    this.groupProxyIds.clear()
    this.groupConfigs.clear()
    this.tenantGroupIds.clear()

    // 先构建 proxyId → groupIds 映射
    const proxyGroupMap = new Map<number, number[]>()
    for (const rel of rels) {
      if (!proxyGroupMap.has(rel.proxyId)) proxyGroupMap.set(rel.proxyId, [])
      proxyGroupMap.get(rel.proxyId)!.push(rel.groupId)
      if (!this.groupProxyIds.has(rel.groupId)) this.groupProxyIds.set(rel.groupId, new Set())
      this.groupProxyIds.get(rel.groupId)!.add(rel.proxyId)
    }

    this.proxyTransportConfigs.clear()
    for (const p of proxies) {
      this.setProxyConfig(p.id, this.buildStaticConfig(p, proxyGroupMap.get(p.id) ?? []))
      if (p.transportConfig) this.proxyTransportConfigs.set(p.id, p.transportConfig)
    }

    this.groupTransportConfigs.clear()
    for (const g of groups) {
      this.setGroupConfig({ id: g.id, tenantId: g.tenantId, name: g.name, status: g.status, transportConfig: g.transportConfig ?? undefined })
      if (g.transportConfig) this.groupTransportConfigs.set(g.id, g.transportConfig)
    }

    this.logger.log(`从数据库加载: ${proxies.length} 个代理, ${groups.length} 个分组, ${rels.length} 个关联`)
  }

  // 确保 Redis 有最新配置（启动时如果 Redis 为空则 seed-if-absent）
  private async ensureRedisState(): Promise<void> {
    const exists = await this.redis.exists(proxyRedisKeys.ProxyPoolKeys.configs)
    if (exists) {
      this.localVersion = Number(await this.redis.get(proxyRedisKeys.ProxyPoolKeys.routeVersion) ?? '0')
      this.logger.log(`Redis 配置已存在, version=${this.localVersion}`)
      return
    }
    this.logger.log('Redis 配置为空，尝试获取锁从 MySQL 种子...')
    const result = await this.lockService.withLock(proxyRedisKeys.ProxyLockKeys.seedLock, async () => {
      if (await this.redis.exists(proxyRedisKeys.ProxyPoolKeys.configs)) {
        this.localVersion = Number(await this.redis.get(proxyRedisKeys.ProxyPoolKeys.routeVersion) ?? '0')
        return
      }
      await this.seedConfigsToRedis()
    }, 30_000)
    if (result === null && this.localVersion === 0) {
      await new Promise(r => setTimeout(r, 2000))
      this.localVersion = Number(await this.redis.get(proxyRedisKeys.ProxyPoolKeys.routeVersion) ?? '0')
      this.logger.log(`未获取到种子锁, 等待后读取 version=${this.localVersion}`)
    }
  }

  // seed-if-absent：用 HSETNX 逐条种子，不 DEL 共享 key
  private async seedConfigsToRedis(): Promise<void> {
    const pipeline = this.redis.pipeline()
    for (const [id, config] of this.proxyConfigs) {
      pipeline.hsetnx(proxyRedisKeys.ProxyPoolKeys.configs, String(id), JSON.stringify(config))
    }
    for (const [id, group] of this.groupConfigs) {
      pipeline.hsetnx(proxyRedisKeys.ProxyPoolKeys.groups, String(id), JSON.stringify(group))
    }
    for (const [groupId, proxyIds] of this.groupProxyIds) {
      if (proxyIds.size > 0) {
        pipeline.sadd(proxyRedisKeys.ProxyPoolKeys.groupMembers(groupId), ...Array.from(proxyIds).map(String))
      }
    }
    pipeline.setnx(proxyRedisKeys.ProxyPoolKeys.routeVersion, '1')
    await pipeline.exec()
    this.localVersion = Number(await this.redis.get(proxyRedisKeys.ProxyPoolKeys.routeVersion) ?? '0')
    this.logger.log(`配置已 seed 到 Redis, version=${this.localVersion}`)
  }

  // 从 Redis 恢复运行时状态（Worker 分片 Hash 格式）
  private async restoreRuntimeStates(): Promise<void> {
    this.proxyStates.clear()
    this.proxyStateKeys.clear()
    let restored = 0

    // SCAN Redis proxy:stats:* (Hash key，每个 field = SHARD_ID)
    let cursor = '0'
    const prefix = proxyRedisKeys.ProxyPoolKeys.statsPrefix
    const now = Date.now()
    do {
      const [nextCursor, keys] = await this.redis.scan(cursor, 'MATCH', `${prefix}*`, 'COUNT', 100)
      cursor = nextCursor
      for (const key of keys) {
        const suffix = key.slice(prefix.length) // "proxyId:contextKey" 或 "proxyId:contextKey:probe"
        if (suffix.endsWith(':probe')) continue
        const colonIdx = suffix.indexOf(':')
        if (colonIdx < 0) continue
        const proxyId = Number(suffix.slice(0, colonIdx))
        const contextKey = suffix.slice(colonIdx + 1)
        if (!proxyId || !contextKey) continue

        try {
          const shardMap = await this.redis.hgetall(key)
          if (!shardMap || !Object.keys(shardMap).length) continue
          // 反序列化所有分片，启动时放宽到 2 分钟
          const activeStates: proxyPoolCore.ProxyRuntimeState[] = []
          for (const json of Object.values(shardMap)) {
            try {
              const s = proxyPoolCore.ProxyRuntimeState.deserialize(proxyId, contextKey, json)
              if (now - s.lastActive <= 120_000) activeStates.push(s)
            } catch (e) { this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)) }
          }
          if (activeStates.length === 0) continue
          // 取最近分片为基础，聚合所有分片的全局视图
          const newest = activeStates.reduce((a, b) => a.lastActive > b.lastActive ? a : b)
          if (activeStates.length > 1) {
            const severity = { closed: 0, half_open: 1, open: 2 } as const
            for (const s of activeStates) {
              if (severity[s.circuitBreaker.state] > severity[newest.circuitBreaker.state]) {
                newest.circuitBreaker = s.circuitBreaker
              }
            }
            for (const s of activeStates) {
              const rss = s.slowStart.serialize()
              const nss = newest.slowStart.serialize()
              if (rss.a && (!nss.a || rss.st < nss.st)) newest.slowStart = s.slowStart
            }
            const config = this.proxyConfigs.get(proxyId)
            if (config) {
              const aggregated = proxyPoolCore.aggregateShardStats(activeStates)
              newest.weight = proxyPoolCore.computeDynamicWeight(config.baseWeight, newest, aggregated)
            }
          }
          await this.redis.eval(proxyRedisKeys.WRITE_STATS_LUA, 2, key, proxyRedisKeys.ProxyPoolKeys.statsKeys(proxyId), '', '', proxyRedisKeys.ProxyPoolKeyTTL.STATS)
          this.setProxyState(`${proxyId}:${contextKey}`, newest)
          restored++
        } catch (e) {
          this.logger.warn(e instanceof Error ? `恢复运行态失败 ${key}: ${e.message}\n${e.stack || e.message}` : String(e))
        }
      }
    } while (cursor !== '0')

    this.logger.log(`从 Redis 恢复 ${restored} 个运行态`)
  }

  // ========== Pub/Sub ==========

  private subscribePubSub(): void {
    this.subRedis = this.redis.duplicate()
    attachRedisConnLog(this.subRedis, 'proxyPool')
    this.subRedis.subscribe(proxyRedisKeys.ProxyPoolKeys.configChangedChannel).catch(e => {
      this.logger.error(e instanceof Error ? `Pub/Sub 订阅失败: ${e.message}\n${e.stack || e.message}` : String(e))
    })
    this.subRedis.on('message', (_channel, _message) => {
      this.logger.debug('收到配置变更通知，重建路由表...')
      this.handleConfigChanged().catch(e => {
        this.logger.error(e instanceof Error ? `处理配置变更失败: ${e.message}\n${e.stack || e.message}` : String(e))
      })
    })
  }

  private async handleConfigChanged(): Promise<void> {
    const remoteVersion = Number(await this.redis.get(proxyRedisKeys.ProxyPoolKeys.routeVersion) ?? '0')
    if (remoteVersion <= this.localVersion) return

    // 从 Redis 拉最新配置重建 L1
    await this.reloadFromRedis()
    this.rebuildAllRouteTables()
    this.localVersion = remoteVersion
    this.logger.log(`路由表已重建, version=${this.localVersion}`)
    for (const cb of this.configChangedCallbacks) {
      try { cb() } catch (e) { this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)) }
    }
  }

  // 从 Redis 重新加载配置到 L1
  private async reloadFromRedis(): Promise<void> {
    const [configsRaw, groupsRaw] = await Promise.all([
      this.redis.hgetall(proxyRedisKeys.ProxyPoolKeys.configs),
      this.redis.hgetall(proxyRedisKeys.ProxyPoolKeys.groups),
    ])

    this.proxyConfigs.clear()
    this.tenantProxyIds.clear()
    this.proxyTransportConfigs.clear()
    for (const [id, json] of Object.entries(configsRaw)) {
      try {
        const config: proxyPool.ProxyStaticConfig = JSON.parse(json)
        config.tenantId ??= 0
        this.setProxyConfig(Number(id), config)
        if (config.transportConfig) this.proxyTransportConfigs.set(Number(id), config.transportConfig)
      } catch (e) { this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)) }
    }

    this.groupConfigs.clear()
    this.tenantGroupIds.clear()
    this.groupTransportConfigs.clear()
    for (const [id, json] of Object.entries(groupsRaw)) {
      try {
        const parsed = JSON.parse(json)
        parsed.tenantId ??= 0
        this.setGroupConfig({ ...parsed, id: Number(id) })
        if (parsed.transportConfig) this.groupTransportConfigs.set(Number(id), parsed.transportConfig)
      } catch (e) { this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)) }
    }

    // 重建 groupProxyIds
    this.groupProxyIds.clear()
    for (const groupId of this.groupConfigs.keys()) {
      const members = await this.redis.smembers(proxyRedisKeys.ProxyPoolKeys.groupMembers(groupId))
      if (members.length > 0) {
        this.groupProxyIds.set(groupId, new Set(members.map(Number)))
      }
    }

    // 重载全局 transport 配置 + 清空 agent 缓存（远程 worker 收到变更后全量重建）
    await this.loadGlobalTransportConfig()
    this.invalidateAllAgents()
  }

  // 注册配置变更回调（远程 worker 收到 pub/sub 后触发）
  onConfigChanged(cb: () => void): void { this.configChangedCallbacks.push(cb) }

  // 发布配置变更通知
  async publishConfigChanged(): Promise<void> {
    await this.redis.incr(proxyRedisKeys.ProxyPoolKeys.routeVersion)
    this.localVersion = Number(await this.redis.get(proxyRedisKeys.ProxyPoolKeys.routeVersion) ?? '0')
    await this.redis.publish(proxyRedisKeys.ProxyPoolKeys.configChangedChannel, String(this.localVersion))
  }

  // TTL 兜底：5min 检查版本号
  @Cron('0 */5 * * * *')
  async checkVersionDrift(): Promise<void> {
    const remoteVersion = Number(await this.redis.get(proxyRedisKeys.ProxyPoolKeys.routeVersion) ?? '0')
    if (remoteVersion > this.localVersion) {
      this.logger.log(`版本号漂移检测: local=${this.localVersion} remote=${remoteVersion}，触发重建`)
      await this.handleConfigChanged()
    }
  }

  // 定时状态刷新：每 5s 扫描所有运行态
  // 1. 熔断恢复：open → half_open
  // 2. 慢启动权重递增：随时间线性增长
  @Cron('*/5 * * * * *')
  refreshRuntimeStates(): void {
    const now = Date.now()
    for (const [stateKey, state] of this.proxyStates) {
      const config = this.proxyConfigs.get(state.proxyId)
      if (!config) continue

      // 本地 GC：120s 无活跃的僵尸状态（覆盖 Redis key 已 TTL 过期、SCAN 看不到的情况）
      if (now - state.lastActive > 120_000) {
        this.deleteProxyState(stateKey)
        this.statsDirty.delete(stateKey)
        this.rebuildProxyRouteEntries(state.proxyId, state.contextKey)
        continue
      }

      let needRebuild = false

      // 熔断恢复检查
      if (state.circuitBreaker.state === 'open') {
        if (state.circuitBreaker.checkHalfOpen()) {
          state.weight = proxyPoolCore.computeDynamicWeight(config.baseWeight, state)
          needRebuild = true
          this.writeThroughState(stateKey, state)
          this.logger.debug(`代理 ${state.proxyId}:${state.contextKey} 熔断冷却结束，进入半开状态`)
        }
      }

      // 慢启动权重刷新：活跃期间每 5s 重算权重
      if (state.slowStart.isActive()) {
        const oldWeight = state.weight
        state.weight = proxyPoolCore.computeDynamicWeight(config.baseWeight, state)
        if (state.weight !== oldWeight) needRebuild = true
      }

      if (needRebuild) {
        this.statsDirty.add(stateKey)
        this.rebuildProxyRouteEntries(state.proxyId, state.contextKey)
      }
    }
  }

  // ========== 路由表重建 ==========

  // 重建所有路由表（fallback + per-context）
  private rebuildAllRouteTables(): void {
    this.rebuildFallbackTable()
    this.rebuildAllContextRouteTables()
  }

  // Step 1: 静态配置 → fallbackTable（按 baseWeight，全量启用+健康代理）
  private rebuildFallbackTable(): void {
    this.fallbackTable.clear()

    for (const [groupId, proxyIds] of this.groupProxyIds) {
      const group = this.groupConfigs.get(groupId)
      if (!group || group.status !== 1) continue // 禁用分组跳过

      const proxies = this.getGroupEligibleProxies(groupId, proxyIds)
        .map(config => proxyPoolCore.buildWeightedProxy(config))

      if (proxies.length > 0) {
        this.fallbackTable.set(groupId, proxyPoolCore.buildRouteEntry(proxies))
      }
    }
  }

  // Step 2: context 状态叠加 → routeTable
  private rebuildAllContextRouteTables(): void {
    this.routeTable.clear()
    this.groupRouteKeys.clear()

    // 收集所有已知的 contextKey
    const contextKeys = new Set<string>()
    for (const state of this.proxyStates.values()) {
      contextKeys.add(state.contextKey)
    }

    // 为每个 groupId × contextKey 构建路由条目
    for (const [groupId, proxyIds] of this.groupProxyIds) {
      const group = this.groupConfigs.get(groupId)
      if (!group || group.status !== 1) continue

      for (const contextKey of contextKeys) {
        this.rebuildContextRouteEntry(groupId, contextKey, proxyIds)
      }
    }
  }

  // 重建单个 groupId:contextKey 路由条目
  private rebuildContextRouteEntry(groupId: number, contextKey: string, proxyIds?: Set<number>): void {
    const ids = proxyIds ?? this.groupProxyIds.get(groupId)
    if (!ids) return

    const group = this.groupConfigs.get(groupId)
    if (!group || group.status !== 1) return

    const proxies = this.getGroupEligibleProxies(groupId, ids).map(config => {
      const state = this.proxyStates.get(`${config.id}:${contextKey}`)
      return proxyPoolCore.buildWeightedProxy(config, state)
    }).filter(p => p.weight > 0)

    const key = `${groupId}:${contextKey}`
    if (proxies.length > 0) {
      this.routeTable.set(key, proxyPoolCore.buildRouteEntry(proxies))
      this.addIndex(this.groupRouteKeys, groupId, key)
    } else {
      this.routeTable.delete(key)
      this.groupRouteKeys.get(groupId)?.delete(key)
    }
  }

  // 获取分组内可参与路由的代理（status=启用 + isHealthy=true）
  private getGroupEligibleProxies(groupId: number, proxyIds: Set<number>): proxyPool.ProxyStaticConfig[] {
    const result: proxyPool.ProxyStaticConfig[] = []
    for (const id of proxyIds) {
      const config = this.proxyConfigs.get(id)
      if (!config) continue
      if (config.tenantId !== this.groupConfigs.get(groupId)?.tenantId) continue
      if (config.status !== proxyEntities.ProxyStatus.ENABLED) continue
      if (!config.isHealthy) continue
      result.push(config)
    }
    return result
  }

  // 局部重建：某个代理的所有相关路由条目
  private rebuildProxyRouteEntries(proxyId: number, contextKey?: string): void {
    const config = this.proxyConfigs.get(proxyId)
    if (!config) return

    for (const groupId of config.groupIds) {
      if (contextKey) {
        this.rebuildContextRouteEntry(groupId, contextKey)
      } else {
        // 重建该分组的 fallback + 所有已知 context
        const ids = this.groupProxyIds.get(groupId)
        if (!ids) continue

        // fallback
        const fallbackProxies = this.getGroupEligibleProxies(groupId, ids).map(c => proxyPoolCore.buildWeightedProxy(c))
        if (fallbackProxies.length > 0) {
          this.fallbackTable.set(groupId, proxyPoolCore.buildRouteEntry(fallbackProxies))
        } else {
          this.fallbackTable.delete(groupId)
        }

        // 所有 context
        const contextKeys = new Set<string>()
        for (const state of this.proxyStates.values()) {
          contextKeys.add(state.contextKey)
        }
        for (const ctx of contextKeys) {
          this.rebuildContextRouteEntry(groupId, ctx, ids)
        }
      }
    }
  }

  // ========== 对外接口：选路（contextKey 必传） ==========

  // 获取可用代理列表（粘性/切换场景遍历用）
  // groupId 为 null/undefined 时返回所有启用+健康的代理（Kiro 无分组约束场景）
  getAvailableProxies(groupId: number | null | undefined, contextKey: string): proxyPool.ReadonlyProxy[] {
    if (!proxyPool.validateContextKey(contextKey)) throw new Error(`Invalid contextKey: ${contextKey}`)

    if (groupId) {
      const group = this.groupConfigs.get(groupId)
      if (!group || !this.canAccessTenant(group.tenantId)) return []
      const entry = this.routeTable.get(`${groupId}:${contextKey}`) ?? this.fallbackTable.get(groupId)
      if (!entry) return []
      // 优先排除 half_open 代理（探测主要通过 sampleProxy/getProxy 触发）
      // 但如果排除后列表为空，保留 probeInFlight=false 的 half_open 代理（防止粘性/Kiro 死锁）
      const nonHalfOpen = entry.proxies.filter(p => p.circuitState !== 'half_open')
      const candidates = nonHalfOpen.length > 0
        ? nonHalfOpen
        : entry.proxies.filter(p => {
            if (p.circuitState !== 'half_open') return true
            const state = this.proxyStates.get(`${p.id}:${contextKey}`)
            return state ? !state.circuitBreaker.probeInFlight : true
          })
      return candidates.map(p => ({
        id: p.id, url: p.url, isHealthy: p.isHealthy, weight: p.weight,
        avgLatencyMs: p.avgLatencyMs, successRate: p.successRate,
        groupIds: p.groupIds, tier: p.tier,
        softConcurrencyLimit: p.softConcurrencyLimit, hardConcurrencyLimit: p.hardConcurrencyLimit,
        circuitState: p.circuitState,
      }))
    }

    // 无分组约束：返回所有启用+健康的代理
    const result: proxyPool.ReadonlyProxy[] = []
    const halfOpenFallback: proxyPool.ReadonlyProxy[] = []
    for (const config of this.getAllProxyConfigs()) {
      if (config.status !== proxyEntities.ProxyStatus.ENABLED || !config.isHealthy) continue
      const state = this.proxyStates.get(`${config.id}:${contextKey}`)
      const proxy = proxyPoolCore.buildReadonlyProxy(config, state)
      if (proxy.weight <= 0) continue
      if (state?.circuitBreaker.state === 'half_open') {
        if (!state.circuitBreaker.probeInFlight) halfOpenFallback.push(proxy)
        continue
      }
      result.push(proxy)
    }
    // 如果没有非 half_open 的代理，用 half_open fallback
    const final = result.length > 0 ? result : halfOpenFallback
    return final.sort((a, b) => b.weight - a.weight)
  }

  // O(1) 加权随机抽样（随机模式用）
  // groupId 为 null/undefined 时从所有可用代理中随机
  async sampleProxy(groupId: number | null | undefined, contextKey: string): Promise<proxyPool.ReadonlyProxy | null> {
    if (!proxyPool.validateContextKey(contextKey)) throw new Error(`Invalid contextKey: ${contextKey}`)

    if (groupId) {
      const group = this.groupConfigs.get(groupId)
      if (!group || !this.canAccessTenant(group.tenantId)) return null
      const entry = this.routeTable.get(`${groupId}:${contextKey}`) ?? this.fallbackTable.get(groupId)
      if (!entry || entry.proxies.length === 0) return null
      return this.sampleFromEntry(entry, contextKey)
    }

    // 无分组约束：从全量可用代理中随机（退化为线性扫描，Kiro 场景低频可接受）
    const available = this.getAvailableProxies(null, contextKey)
    if (available.length === 0) return null
    // 简单加权随机
    const totalWeight = available.reduce((sum, p) => sum + p.weight, 0)
    if (totalWeight <= 0) return available[Math.floor(Math.random() * available.length)]
    let r = Math.random() * totalWeight
    let selected: proxyPool.ReadonlyProxy | null = null
    for (const p of available) {
      r -= p.weight
      if (r <= 0) { selected = p; break }
    }
    if (!selected) selected = available[available.length - 1]

    // half_open 探测门控（同步 Redis 锁）
    if (selected.circuitState === 'half_open') {
      const acquired = await this.tryAcquireDistributedProbe(selected.id, contextKey)
      if (!acquired) {
        const fallback = available.find(p => p.circuitState !== 'half_open')
        return fallback ?? null
      }
    }
    return selected
  }

  // 从路由条目中抽样，处理 half_open 探测门控
  // 如果抽中 half_open 代理但 probe 已在飞，最多重试 3 次换一个
  private async sampleFromEntry(entry: proxyPoolCore.RouteEntry, contextKey: string): Promise<proxyPool.ReadonlyProxy | null> {
    for (let attempt = 0; attempt < 3; attempt++) {
      const sampled = entry.aliasTable.sample()
      if (!sampled) return null

      // 非 half_open 直接返回
      if (sampled.circuitState !== 'half_open') {
        return {
          id: sampled.id, url: sampled.url, isHealthy: sampled.isHealthy, weight: sampled.weight,
          avgLatencyMs: sampled.avgLatencyMs, successRate: sampled.successRate,
          groupIds: sampled.groupIds, tier: sampled.tier,
          softConcurrencyLimit: sampled.softConcurrencyLimit, hardConcurrencyLimit: sampled.hardConcurrencyLimit,
          circuitState: sampled.circuitState,
        }
      }

      // half_open: 同步获取分布式探测权
      const acquired = await this.tryAcquireDistributedProbe(sampled.id, contextKey)
      if (acquired) {
        return {
          id: sampled.id, url: sampled.url, isHealthy: sampled.isHealthy, weight: 1,
          avgLatencyMs: sampled.avgLatencyMs, successRate: sampled.successRate,
          groupIds: sampled.groupIds, tier: sampled.tier,
          softConcurrencyLimit: sampled.softConcurrencyLimit, hardConcurrencyLimit: sampled.hardConcurrencyLimit,
          circuitState: sampled.circuitState,
        }
      }
      // probe 已在飞，重试抽样
    }
    // 3 次都抽中 half_open 且 probe 在飞，从列表中选第一个非 half_open 的
    for (const p of entry.proxies) {
      if (p.circuitState !== 'half_open') {
        return {
          id: p.id, url: p.url, isHealthy: p.isHealthy, weight: p.weight,
          avgLatencyMs: p.avgLatencyMs, successRate: p.successRate,
          groupIds: p.groupIds, tier: p.tier,
          softConcurrencyLimit: p.softConcurrencyLimit, hardConcurrencyLimit: p.hardConcurrencyLimit,
          circuitState: p.circuitState,
        }
      }
    }
    return null
  }

  // 分布式探测权获取：本地 tryAcquireProbe + Redis SETNX 双重门控
  private async tryAcquireDistributedProbe(proxyId: number, contextKey: string): Promise<boolean> {
    const state = this.proxyStates.get(`${proxyId}:${contextKey}`)
    if (!state?.circuitBreaker.tryAcquireProbe()) return false
    // 本地成功，同步检查 Redis 分布式锁
    const probeKey = `${proxyRedisKeys.ProxyPoolKeys.stats(proxyId, contextKey)}:probe`
    let acquired: string | null
    try {
      acquired = await this.redis.set(probeKey, SHARD_ID, 'EX', 120, 'NX')
    } catch (e) {
      this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
      // Redis 异常，回滚本地状态防止死锁
      state.circuitBreaker.probeInFlight = false
      return false
    }
    if (!acquired) {
      // Redis 锁被其他实例抢走，回滚本地状态
      state.circuitBreaker.probeInFlight = false
      return false
    }
    this.statsDirty.add(`${proxyId}:${contextKey}`)
    return true
  }

  // 获取单个代理的 per-context 状态
  // 注意：half_open 探测需要同步 Redis 锁，此方法为 async
  async getProxy(proxyId: number, contextKey: string): Promise<proxyPool.ReadonlyProxy | null> {
    if (!proxyPool.validateContextKey(contextKey)) throw new Error(`Invalid contextKey: ${contextKey}`)

    const config = this.proxyConfigs.get(proxyId)
    if (!config || !this.canAccessTenant(config.tenantId)) return null

    const state = this.proxyStates.get(`${proxyId}:${contextKey}`)
    // half_open 时尝试获取分布式探测权
    if (state?.circuitBreaker.state === 'half_open') {
      const acquired = await this.tryAcquireDistributedProbe(proxyId, contextKey)
      if (!acquired) {
        const proxy = proxyPoolCore.buildReadonlyProxy(config, state)
        return { ...proxy, weight: 0 }
      }
    }
    return proxyPoolCore.buildReadonlyProxy(config, state)
  }

  // 反馈请求结果
  // successIsTransport=true 用于健康/质量探测：探测的 HTTP 状态码就是对"代理自身可用性"的裁决，
  // 此时 success 直接作为传输成败（不走"收到响应即成功"的业务推断），且保留按状态码分类的 errorType 供诊断
  recordResult(proxyId: number, contextKey: string, success: boolean, latencyMs: number, statusCode?: number, errorType?: string, successIsTransport = false): void {
    if (!proxyPool.validateContextKey(contextKey)) return

    const config = this.proxyConfigs.get(proxyId)
    if (!config) return

    const stateKey = `${proxyId}:${contextKey}`
    let state = this.proxyStates.get(stateKey)
    const isNew = !state

    if (!state) {
      state = new proxyPoolCore.ProxyRuntimeState(proxyId, contextKey)
      this.setProxyState(stateKey, state)
    }

    const oldWeight = state.weight
    const oldCircuitState = state.circuitBreaker.state

    // 传输层裁决 [人工决策-2026-05-31 01:32:24]：
    //   业务流量(默认)：收到任何 HTTP 响应即代理已送达=传输成功（业务 4xx/5xx 归业务侧，不降代理权）
    //   健康/质量探测(successIsTransport)：探测结果就是对代理自身的裁决，success 即传输成败
    const transportOk = successIsTransport ? success : proxyPool.isProxyTransportOk(success, statusCode)
    // 错误分类按传输层口径：传输成功不归任何代理错误类型；传输失败才分类（connect/timeout/goaway/状态码）
    // 健康探测失败时 errorType/状态码得以保留，供"代理自身问题"诊断（业务流量则不分类，避免污染告警）
    const resolvedErrorType = transportOk ? undefined : (errorType || proxyPool.classifyProxyErrorFromStatus(statusCode))

    // 记录到滑动窗口 + 熔断器（传入已裁决的 transportOk）
    state.record(transportOk, latencyMs, resolvedErrorType)

    // GOAWAY 不计入监控统计（不是真实失败）
    if (resolvedErrorType === 'goaway') {
      // half_open 探测时仍需释放 Redis probe 锁
      if (oldCircuitState === 'half_open') {
        const probeKey = `${proxyRedisKeys.ProxyPoolKeys.stats(proxyId, contextKey)}:probe`
        this.redis.eval(proxyRedisKeys.RELEASE_LOCK_LUA, 1, probeKey, SHARD_ID).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
      }
      return
    }

    // ClickHouse ring buffer: 请求级明细（ok/et 按传输层口径，业务 4xx/5xx 记为已送达 ok）
    if (this.requestLogRing.length < this.REQUEST_LOG_RING_LIMIT) {
      const et = transportOk ? 'ok' : (resolvedErrorType || 'other')
      this.requestLogRing.push({ t: Date.now(), tid: config.tenantId, pid: proxyId, ctx: contextKey, ok: transportOk ? 1 : 0, ms: latencyMs, et })
    }

    // MySQL 增量累加（successes 按传输层口径，与熔断/权重一致，避免统计与调度分裂）
    const delta = this.mysqlDelta.get(proxyId)
    if (delta) {
      delta.requests++
      if (transportOk) delta.successes++
      delta.totalLatencyMs += latencyMs
    } else {
      this.mysqlDelta.set(proxyId, { requests: 1, successes: transportOk ? 1 : 0, totalLatencyMs: latencyMs })
    }

    // half_open 探测完成（无论成功失败），清理 Redis probe 锁（仅删自己的）
    if (oldCircuitState === 'half_open') {
      const probeKey = `${proxyRedisKeys.ProxyPoolKeys.stats(proxyId, contextKey)}:probe`
      this.redis.eval(proxyRedisKeys.RELEASE_LOCK_LUA, 1, probeKey, SHARD_ID).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }

    // half_open 试探成功 → closed + 启动慢启动（文档要求平滑恢复）
    if (oldCircuitState === 'half_open' && state.circuitBreaker.state === 'closed') {
      state.slowStart.start()
    }

    // 重新计算动态权重
    state.weight = proxyPoolCore.computeDynamicWeight(config.baseWeight, state)

    // 标记脏数据
    this.statsDirty.add(stateKey)

    // 首次创建 → 立即物化该 context 的路由条目
    if (isNew) {
      for (const groupId of config.groupIds) {
        this.rebuildContextRouteEntry(groupId, contextKey)
      }
      return
    }

    // 熔断状态变化 或 权重变化超过阈值 → 局部重建
    const circuitChanged = state.circuitBreaker.state !== oldCircuitState
    const weightChanged = Math.abs(state.weight - oldWeight) >= 10 || (oldWeight > 0 && state.weight === 0) || (oldWeight === 0 && state.weight > 0)
    if (circuitChanged || weightChanged) {
      this.rebuildProxyRouteEntries(proxyId, contextKey)
    }

    // 熔断状态变化 → write-through 到 Redis（其他 Worker 5s 内感知）
    if (circuitChanged) this.writeThroughState(stateKey, state)
  }

  // 记录代理切换事件（纯内存 buffer，定时 flush 到 ClickHouse）
  recordProxySwitch(event: Omit<proxyPool.ProxySwitchLogEntry, 'eventTime' | 'tenantId'>): void {
    if (this.switchLogBuffer.length >= this.SWITCH_LOG_BUFFER_LIMIT) return
    const from = this.proxyConfigs.get(event.proxyIdFrom)
    const to = this.proxyConfigs.get(event.proxyIdTo)
    if (from && to && from.tenantId !== to.tenantId) throw bizError('FORBIDDEN')
    const tenantId = from?.tenantId ?? to?.tenantId ?? tenantContext.getRequiredTenantId()
    if (!this.canAccessTenant(tenantId)) throw bizError('FORBIDDEN')
    this.switchLogBuffer.push({ eventTime: new Date().toISOString(), ...event, tenantId })
  }

  // 仅释放 probe 占位，不影响熔断器状态（SSRF/cancel 等非正常退出路径）
  releaseProbeOnly(proxyId: number, contextKey: string): void {
    const stateKey = `${proxyId}:${contextKey}`
    const state = this.proxyStates.get(stateKey)
    if (!state) return
    const cb = state.circuitBreaker
    if (cb.state === 'half_open' && cb.probeInFlight) {
      cb.probeInFlight = false
      const probeKey = `${proxyRedisKeys.ProxyPoolKeys.stats(proxyId, contextKey)}:probe`
      this.redis.eval(proxyRedisKeys.RELEASE_LOCK_LUA, 1, probeKey, SHARD_ID).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
      this.writeThroughState(stateKey, state)
    }
  }

  // probe 锁续租（heartbeat 定时器调用，非 probe 请求时内部判断直接跳过）
  renewProbeLock(proxyId: number, contextKey: string): void {
    const state = this.proxyStates.get(`${proxyId}:${contextKey}`)
    if (!state?.circuitBreaker.probeInFlight) return
    const probeKey = `${proxyRedisKeys.ProxyPoolKeys.stats(proxyId, contextKey)}:probe`
    this.redis.eval(proxyRedisKeys.RENEW_LOCK_LUA, 1, probeKey, SHARD_ID, '120').catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
  }

  // ========== 对外接口：静态配置查询（不涉及 per-context） ==========

  getProxyConfig(proxyId: number): proxyPool.ProxyStaticConfig | null {
    const config = this.proxyConfigs.get(proxyId)
    return config && this.canAccessTenant(config.tenantId) ? config : null
  }

  getEnabledProxyConfigs(): proxyPool.ProxyStaticConfig[] {
    return this.getAllProxyConfigs().filter(p => p.status === proxyEntities.ProxyStatus.ENABLED)
  }

  getAllProxyConfigs(): proxyPool.ProxyStaticConfig[] {
    const tenantId = this.tenantWhere().tenantId
    if (tenantId === undefined) return Array.from(this.proxyConfigs.values())
    return Array.from(this.tenantProxyIds.get(tenantId) ?? [], id => this.proxyConfigs.get(id)!).filter(Boolean)
  }

  // 已到期且配置了回退的代理（expiresAt<now 且 fallbackMode!='none'），供 upstream 域回退绑定账号
  getExpiredProxies(nowMs: number): proxyPool.ExpiredProxyFallback[] {
    const result: proxyPool.ExpiredProxyFallback[] = []
    for (const config of this.getAllProxyConfigs()) {
      if (config.fallbackMode === 'none') continue
      if (config.expiresAtMs === undefined || config.expiresAtMs >= nowMs) continue
      result.push({ id: config.id, fallbackMode: config.fallbackMode, backupProxyId: config.backupProxyId })
    }
    return result
  }

  // 即将到期代理数（now < expiresAt <= now + expiryWarnDays，供告警/展示）
  countExpiringSoon(nowMs: number): number {
    let count = 0
    for (const config of this.getAllProxyConfigs()) {
      if (config.expiryWarnDays <= 0 || config.expiresAtMs === undefined) continue
      if (config.expiresAtMs <= nowMs) continue
      if (config.expiresAtMs <= nowMs + config.expiryWarnDays * 86400_000) count++
    }
    return count
  }

  // 健康状态变更回调（健康检查服务 await 调用）
  // 完成后 DB/Redis/路由全部已更新
  async onHealthChanged(proxyId: number, healthy: boolean): Promise<void> {
    const config = this.proxyConfigs.get(proxyId)
    if (!config) return

    if (healthy) {
      // DB 更新（await 确保控制器返回时 DB 已落库）
      await this.proxyRepo.update(proxyId, { isHealthy: 1, healthCheckFailures: 0, lastHealthCheck: new Date(), updateTime: new Date() })
      // 只在状态真正变化（不健康→健康）时才慢启动和广播
      if (!config.isHealthy) {
        config.isHealthy = true
        // Redis MUST complete before publish（消除其他 worker 读到旧 isHealthy 的竞态）
        await this.redis.hset(proxyRedisKeys.ProxyPoolKeys.configs, String(proxyId), JSON.stringify(config))
        // 健康恢复 → 慢启动 + 重建路由 + write-through
        for (const [stateKey, state] of this.proxyStates) {
          if (stateKey.startsWith(`${proxyId}:`)) {
            state.slowStart.start()
            state.weight = proxyPoolCore.computeDynamicWeight(config.baseWeight, state)
            this.writeThroughState(stateKey, state)
          }
        }
        this.rebuildProxyRouteEntries(proxyId)
        await this.publishConfigChanged()
      }
      return
    }

    // 不健康路径
    await this.proxyRepo.createQueryBuilder()
      .update()
      .set({ healthCheckFailures: () => 'health_check_failures + 1', lastHealthCheck: new Date(), updateTime: new Date() })
      .where('id = :id', { id: proxyId })
      .execute()
    const p = await this.proxyRepo.findOne({ where: { id: proxyId }, select: { id: true, healthCheckFailures: true } })
    if (!p) return
    if (p.healthCheckFailures >= 3 && config.isHealthy) {
      await this.proxyRepo.update(proxyId, { isHealthy: 0, updateTime: new Date() })
      config.isHealthy = false
      await this.redis.hset(proxyRedisKeys.ProxyPoolKeys.configs, String(proxyId), JSON.stringify(config))
      this.rebuildProxyRouteEntries(proxyId)
      await this.publishConfigChanged()
    }
  }

  // 清洗 transportConfig：去掉 null/undefined 字段，空对象返回 null（不存数据库）
  private sanitizeTransportConfig(tc?: proxyPool.TransportConfig | null): proxyPool.TransportConfig | null {
    if (!tc) return null
    const cleaned: Record<string, unknown> = {}
    for (const [k, v] of Object.entries(tc)) {
      if (v !== null && v !== undefined) cleaned[k] = v
    }
    return Object.keys(cleaned).length > 0 ? cleaned as proxyPool.TransportConfig : null
  }

  // ========== CRUD（写路径：MySQL → Redis → INCR → PUBLISH） ==========

  // DTO 的 expiresAt 是业务时区时间字符串，转 UTC Date 存库（空串=清除到期）；null 用于清除可空列，故返回宽松写入形状
  private normalizeExpiryParams(dto: proxyDtos.CreateProxyDto | proxyDtos.UpdateProxyDto): { expiresAt?: Date | null; fallbackMode?: string; backupProxyId?: number | null; expiryWarnDays?: number } {
    const out: { expiresAt?: Date | null; fallbackMode?: string; backupProxyId?: number | null; expiryWarnDays?: number } = {}
    if (dto.expiresAt !== undefined) out.expiresAt = dto.expiresAt ? parseBizTime(dto.expiresAt) : null
    if (dto.fallbackMode !== undefined) out.fallbackMode = dto.fallbackMode
    if (dto.backupProxyId !== undefined) out.backupProxyId = dto.backupProxyId
    if (dto.expiryWarnDays !== undefined) out.expiryWarnDays = dto.expiryWarnDays
    return out
  }

  async create(dto: proxyDtos.CreateProxyDto): Promise<proxyEntities.ProxyPool> {
    await this.validateProxyReferences(dto)
    const { name, url, baseWeight, tier, transportConfig } = dto
    const params = { name, url, baseWeight, tier, transportConfig: transportConfig ? this.sanitizeTransportConfig(transportConfig) : undefined, ...this.normalizeExpiryParams(dto) }
    const saved = await this.proxyRepo.save(this.proxyRepo.create({ createTime: new Date(), updateTime: new Date(), ...params, tenantId: tenantContext.getRequiredTenantId() }))
    await this.reloadProxyConfig(saved.id)
    await this.syncSingleProxyToRedis(saved.id)
    this.rebuildAllRouteTables()
    await this.publishConfigChanged()
    return saved
  }

  async createMany(items: Array<{ name: string; url: string }>): Promise<{ created: number; failed: number; createdIds: number[]; errors: Array<{ index: number; url: string; reason: string }> }> {
    if (!Array.isArray(items) || !items.length) return { created: 0, failed: 0, createdIds: [], errors: [] }

    const validItems: Array<{ name: string; url: string }> = []
    const errors: Array<{ index: number; url: string; reason: string }> = []
    // socks4 已移除；保留 socks5 家族全集（与 Go 校验、proxy_pool_utils ALLOWED_PROTOCOLS 一致）[人工决策-2026-06-08 03:13:58]
    const urlPattern = /^(https?|socks5\+tls|socks5h|socks5):\/\/([^:@]+:[^:@]+@)?[^:/?#]+:\d+$/i

    items.forEach((item, i) => {
      const url = item.url?.trim()
      if (!url) {
        errors.push({ index: i, url: item.url, reason: 'URL 为空' })
      } else if (!urlPattern.test(url)) {
        errors.push({ index: i, url, reason: 'URL 格式错误，需要 protocol://host:port' })
      } else {
        validItems.push({ ...item, url })
      }
    })

    if (!validItems.length) return { created: 0, failed: errors.length, createdIds: [], errors }

    const now = new Date()
    const tenantId = tenantContext.getRequiredTenantId()
    const entities = validItems.map(item => this.proxyRepo.create({ createTime: now, updateTime: now, ...item, tenantId }))
    const saved = await this.proxyRepo.save(entities)
    for (const p of saved) await this.reloadProxyConfig(p.id)
    // 增量写入新代理配置（不清理已有数据，与 create 单个模式一致）
    const redisPipeline = this.redis.pipeline()
    for (const p of saved) {
      const config = this.proxyConfigs.get(p.id)
      if (config) redisPipeline.hset(proxyRedisKeys.ProxyPoolKeys.configs, String(p.id), JSON.stringify(config))
    }
    await redisPipeline.exec()
    this.rebuildAllRouteTables()
    await this.publishConfigChanged()
    return { created: saved.length, failed: errors.length, createdIds: saved.map(p => p.id), errors }
  }

  async update(id: number, dto: proxyDtos.UpdateProxyDto): Promise<proxyEntities.ProxyPool> {
    await this.findById(id)
    await this.validateProxyReferences(dto)
    const { name, url, status, baseWeight, tier, transportConfig } = dto
    const params: Partial<proxyEntities.ProxyPool> = {}
    if (name !== undefined) params.name = name
    if (url !== undefined) params.url = url
    if (status !== undefined) params.status = status
    if (baseWeight !== undefined) params.baseWeight = baseWeight
    if (tier !== undefined) params.tier = tier
    if (transportConfig !== undefined) params.transportConfig = this.sanitizeTransportConfig(transportConfig)
    this.invalidateProxyAgents(id)
    // 到期字段含可空列(expiresAt/backupProxyId 置 null 表清除)，并入 update 形状（TypeORM 允许 null）
    await this.proxyRepo.update({ id, ...this.tenantWhere() }, { ...params, ...this.normalizeExpiryParams(dto), updateTime: new Date() })
    await this.reloadProxyConfig(id)
    await this.syncSingleProxyToRedis(id)
    this.rebuildAllRouteTables()
    await this.publishConfigChanged()
    return this.findById(id)
  }

  async delete(id: number): Promise<void> {
    await this.withGroupWriteLock(async () => {
      await this.findById(id)
      this.removeProxyFromMemory(id)
      await this.relRepo.delete({ proxyId: id, ...this.tenantWhere() })
      await this.proxyRepo.delete({ id, ...this.tenantWhere() })
      await this.redis.hdel(proxyRedisKeys.ProxyPoolKeys.configs, String(id))
      this.rebuildAllRouteTables()
      await this.publishConfigChanged()
    })
  }

  async deleteMany(ids: number[]): Promise<void> {
    await this.withGroupWriteLock(async () => {
      const uniqueIds = [...new Set(ids)]
      const records = await this.proxyRepo.findBy({ id: In(uniqueIds), ...this.tenantWhere() })
      if (records.length !== uniqueIds.length) throw bizError('NOT_FOUND')
      for (const id of ids) this.removeProxyFromMemory(id)
      await this.relRepo.delete({ proxyId: In(ids), ...this.tenantWhere() })
      await this.proxyRepo.delete({ id: In(ids), ...this.tenantWhere() })
      const pipeline = this.redis.pipeline()
      for (const id of ids) pipeline.hdel(proxyRedisKeys.ProxyPoolKeys.configs, String(id))
      await pipeline.exec()
      this.rebuildAllRouteTables()
      await this.publishConfigChanged()
    })
  }

  async getInitData(healthService: { getConfig(): any }) {
    const [proxies, groups, rels] = await Promise.all([
      this.proxyRepo.find({ where: this.tenantWhere(), order: { id: 'DESC' } }),
      this.groupRepo.find({ where: this.tenantWhere(), order: { sort: 'ASC', id: 'ASC' } }),
      this.relRepo.find({ where: this.tenantWhere() }),
    ])
    const proxyGroups: Record<number, number[]> = {}
    for (const rel of rels) {
      if (!proxyGroups[rel.proxyId]) proxyGroups[rel.proxyId] = []
      proxyGroups[rel.proxyId].push(rel.groupId)
    }
    return {
      proxies: { rows: proxies, total: proxies.length },
      groups: { rows: groups },
      proxyGroups,
      healthCheckConfig: healthService.getConfig(),
      transportConfig: this.getTransportConfig(),
    }
  }

  async findAll(query: { name?: string; status?: proxyEntities.ProxyStatus; isHealthy?: number; pageNum?: number; pageSize?: number }): Promise<{ list: proxyEntities.ProxyPool[]; total: number }> {
    const { name, status, isHealthy, pageNum, pageSize } = query
    const where: any = this.tenantWhere()
    if (name) where.name = Like(`%${name}%`)
    if (status !== undefined) where.status = status
    if (isHealthy !== undefined) where.isHealthy = isHealthy

    if (!pageNum && !pageSize) {
      const [list, total] = await this.proxyRepo.findAndCount({ where, order: { id: 'DESC' } })
      return { list, total }
    }

    const [list, total] = await this.proxyRepo.findAndCount({ where, skip: ((pageNum || 1) - 1) * (pageSize || 10), take: pageSize || 10, order: { id: 'DESC' } })
    return { list, total }
  }

  async findById(id: number): Promise<proxyEntities.ProxyPool> {
    const proxy = await this.proxyRepo.findOneBy({ id, ...this.tenantWhere() })
    if (!proxy) throw bizError('NOT_FOUND')
    return proxy
  }

  // 重新加载单个代理配置到 L1
  private async reloadProxyConfig(id: number): Promise<void> {
    const p = await this.proxyRepo.findOne({ where: { id } })
    if (!p) { this.removeProxyFromMemory(id); return }

    const rels = await this.relRepo.find({ where: { proxyId: id } })
    const groupIds = rels.map(r => r.groupId)

    this.setProxyConfig(id, this.buildStaticConfig(p, groupIds))
    if (p.transportConfig) {
      this.proxyTransportConfigs.set(id, p.transportConfig)
    } else {
      this.proxyTransportConfigs.delete(id)
    }
  }

  // 实体 → 静态配置（loadFromDatabase 和 reloadProxyConfig 共用，含到期回退字段）
  private buildStaticConfig(p: proxyEntities.ProxyPool, groupIds: number[]): proxyPool.ProxyStaticConfig {
    return {
      id: p.id, tenantId: p.tenantId, name: p.name, url: p.url, status: p.status,
      isHealthy: p.isHealthy === 1,
      baseWeight: p.baseWeight ?? 30,
      tier: p.tier ?? 3,
      groupIds,
      softConcurrencyLimit: p.softConcurrencyLimit ?? 0,
      hardConcurrencyLimit: p.hardConcurrencyLimit ?? 0,
      transportConfig: p.transportConfig ?? undefined,
      expiresAtMs: p.expiresAt ? p.expiresAt.getTime() : undefined,
      fallbackMode: p.fallbackMode ?? 'none',
      backupProxyId: p.backupProxyId ?? undefined,
      expiryWarnDays: p.expiryWarnDays ?? 0,
    }
  }

  // 同步单个代理到 Redis
  private async syncSingleProxyToRedis(id: number): Promise<void> {
    const config = this.proxyConfigs.get(id)
    if (!config) return
    await this.redis.hset(proxyRedisKeys.ProxyPoolKeys.configs, String(id), JSON.stringify(config))
  }

  // 从内存移除代理
  private removeProxyFromMemory(id: number): void {
    this.invalidateProxyAgents(id)
    const config = this.proxyConfigs.get(id)
    if (config) this.tenantProxyIds.get(config.tenantId)?.delete(id)
    this.proxyConfigs.delete(id)
    this.proxyTransportConfigs.delete(id)
    // 清理运行态
    for (const key of this.proxyStateKeys.get(id) ?? []) {
      this.deleteProxyState(key)
      this.statsDirty.delete(key)
    }
    this.proxyStateKeys.delete(id)
    // 从分组缓存移除
    for (const proxyIds of this.groupProxyIds.values()) proxyIds.delete(id)
  }

  // ========== 统计回写 ==========

  // 关键状态变更 write-through（fire-and-forget，不阻塞热路径）
  // Worker 分片：写入 Hash field = SHARD_ID
  private writeThroughState(stateKey: string, state: proxyPoolCore.ProxyRuntimeState): void {
    const colonIdx = stateKey.indexOf(':')
    const proxyId = Number(stateKey.slice(0, colonIdx))
    const contextKey = stateKey.slice(colonIdx + 1)
    const statsKey = proxyRedisKeys.ProxyPoolKeys.stats(proxyId, contextKey)
    this.redis.eval(proxyRedisKeys.WRITE_STATS_LUA, 2, statsKey, proxyRedisKeys.ProxyPoolKeys.statsKeys(proxyId), SHARD_ID, state.serialize(), proxyRedisKeys.ProxyPoolKeyTTL.STATS)
      .catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
  }

  // 5s → Redis (L2) Worker 分片写入 + 读回所有分片聚合
  @Cron('*/5 * * * * *')
  async syncStatsToRedis(): Promise<void> {
    if (this.isSyncingRedis) return
    this.isSyncingRedis = true

    const dirtyKeys = this.statsDirty
    this.statsDirty = new Set()

    try {
      // Phase 1: 写 dirty 到 Redis（每个 Worker 只写自己的分片 field）
      if (dirtyKeys.size > 0) {
        const writePipeline = this.redis.pipeline()
        for (const stateKey of dirtyKeys) {
          const state = this.proxyStates.get(stateKey)
          if (!state) continue
          const colonIdx = stateKey.indexOf(':')
          const statsKey = proxyRedisKeys.ProxyPoolKeys.stats(Number(stateKey.slice(0, colonIdx)), stateKey.slice(colonIdx + 1))
          writePipeline.eval(proxyRedisKeys.WRITE_STATS_LUA, 2, statsKey, proxyRedisKeys.ProxyPoolKeys.statsKeys(state.proxyId), SHARD_ID, state.serialize(), proxyRedisKeys.ProxyPoolKeyTTL.STATS)
        }
        await writePipeline.exec()
      }

      // Phase 2: SCAN Redis 读回所有分片，聚合更新
      let cursor = '0'
      const prefix = proxyRedisKeys.ProxyPoolKeys.statsPrefix
      let merged = 0
      const now = Date.now()
      do {
        const [nextCursor, keys] = await this.redis.scan(cursor, 'MATCH', `${prefix}*`, 'COUNT', 100)
        cursor = nextCursor
        if (keys.length === 0) continue

        const readPipeline = this.redis.pipeline()
        const keyList: string[] = []
        for (const key of keys) {
          const suffix = key.slice(prefix.length)
          if (suffix.endsWith(':probe')) continue
          // 本轮 dirty 的也读回（需要聚合其他 Worker 的分片）
          readPipeline.hgetall(key)
          keyList.push(suffix)
        }
        if (keyList.length === 0) continue

        const results = await readPipeline.exec()
        for (let i = 0; i < keyList.length; i++) {
          const stateKey = keyList[i]
          const [err, shardMap] = results[i]
          if (err || !shardMap || typeof shardMap !== 'object') continue
          try {
            const colonIdx = stateKey.indexOf(':')
            const proxyId = Number(stateKey.slice(0, colonIdx))
            const contextKey = stateKey.slice(colonIdx + 1)
            if (!proxyId || !contextKey) continue
            const config = this.proxyConfigs.get(proxyId)
            if (!config) continue

            // 反序列化所有活跃分片（30s 内），收集死分片 field 待清理
            const activeStates: proxyPoolCore.ProxyRuntimeState[] = []
            const staleFields: string[] = []
            for (const [field, json] of Object.entries(shardMap as Record<string, string>)) {
              try {
                const s = proxyPoolCore.ProxyRuntimeState.deserialize(proxyId, contextKey, json)
                if (now - s.lastActive <= 30_000) activeStates.push(s)
                else staleFields.push(field)
              } catch (e) { this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)); staleFields.push(field) }
            }
            // 清理死 worker 分片（field 级，不影响活跃 worker）
            if (staleFields.length > 0) {
              const statsKey = proxyRedisKeys.ProxyPoolKeys.stats(proxyId, contextKey)
              this.redis.hdel(statsKey, ...staleFields).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
            }
            if (activeStates.length === 0) {
              // 所有分片 >30s 无活跃：只清本地，Redis key 由 TTL 自然过期
              if (this.proxyStates.has(stateKey)) {
                this.deleteProxyState(stateKey)
                this.statsDirty.delete(stateKey)
                for (const groupId of config.groupIds) this.rebuildContextRouteEntry(groupId, contextKey)
              }
              continue
            }

            const local = this.proxyStates.get(stateKey)
            if (!local) {
              // 本 Worker 无该 key：取最近活跃的分片作为基础，然后聚合所有分片的全局视图
              const newest = activeStates.reduce((a, b) => a.lastActive > b.lastActive ? a : b)
              this.setProxyState(stateKey, newest)
              // 聚合熔断器/慢启动/权重（和已有 context 相同的逻辑）
              const severity = { closed: 0, half_open: 1, open: 2 } as const
              for (const s of activeStates) {
                if (severity[s.circuitBreaker.state] > severity[newest.circuitBreaker.state]) {
                  newest.circuitBreaker = s.circuitBreaker
                }
              }
              for (const s of activeStates) {
                const rss = s.slowStart.serialize()
                const nss = newest.slowStart.serialize()
                if (rss.a && (!nss.a || rss.st < nss.st)) newest.slowStart = s.slowStart
              }
              const aggregated = proxyPoolCore.aggregateShardStats(activeStates)
              newest.weight = proxyPoolCore.computeDynamicWeight(config.baseWeight, newest, aggregated)
              for (const groupId of config.groupIds) this.rebuildContextRouteEntry(groupId, contextKey)
              merged++
            } else {
              // 聚合更新
              const severity = { closed: 0, half_open: 1, open: 2 } as const
              // 1. 熔断器：取所有活跃分片中最严格
              for (const s of activeStates) {
                if (severity[s.circuitBreaker.state] > severity[local.circuitBreaker.state]) {
                  local.circuitBreaker = s.circuitBreaker
                }
              }
              // 2. 慢启动：取最早的活跃 startTime
              for (const s of activeStates) {
                const rss = s.slowStart.serialize()
                const lss = local.slowStart.serialize()
                if (rss.a && (!lss.a || rss.st < lss.st)) local.slowStart = s.slowStart
              }
              // 3. 更新本地 lastActive（取所有活跃分片中最新的）
              const newestActive = activeStates.reduce((max, s) => Math.max(max, s.lastActive), 0)
              local.lastActive = Math.max(local.lastActive, newestActive)
              // 4. 权重：基于聚合统计重算（全局视图）
              const aggregated = proxyPoolCore.aggregateShardStats(activeStates)
              local.weight = proxyPoolCore.computeDynamicWeight(config.baseWeight, local, aggregated)
              this.rebuildProxyRouteEntries(proxyId, contextKey)
              merged++
            }
          } catch (e) { this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)) }
        }
      } while (cursor !== '0')

      if (dirtyKeys.size > 0 || merged > 0) {
        this.logger.debug(`同步运行态: wrote=${dirtyKeys.size} merged=${merged}`)
      }
    } finally {
      this.isSyncingRedis = false
    }
  }

  // ========== Agent 缓存 ==========

  // 三级配置解析: 全局 ← 分组 ← 代理
  private resolveEffectiveConfig(proxyId?: number, groupId?: number): Required<proxyPool.TransportConfig> {
    const proxy = proxyId ? this.proxyConfigs.get(proxyId) : undefined
    const group = groupId ? this.groupConfigs.get(groupId) : undefined
    if (proxyId && (!proxy || !this.canAccessTenant(proxy.tenantId))) throw bizError('NOT_FOUND')
    if (groupId && (!group || !this.canAccessTenant(group.tenantId))) throw bizError('NOT_FOUND')
    if (tenantContext.isEnabled() && proxy && group && proxy.tenantId !== group.tenantId) throw bizError('NOT_FOUND')
    const tenantId = tenantContext.isEnabled() ? (proxy?.tenantId ?? group?.tenantId ?? tenantContext.getRequiredTenantId()) : 0
    return proxyPoolCore.resolveTransportConfig(
      this.tenantTransportConfigs.get(tenantId),
      groupId ? this.groupTransportConfigs.get(groupId) : undefined,
      proxyId ? this.proxyTransportConfigs.get(proxyId) : undefined,
    )
  }

  getEffectiveTransportConfig(proxyId?: number, groupId?: number): Required<proxyPool.TransportConfig> {
    return this.resolveEffectiveConfig(proxyId, groupId)
  }

  private makeAgentCacheKey(proxyUrl: string, proxyId?: number, groupId?: number): string {
    return proxyId != null ? `${proxyId}:${groupId ?? 0}` : `${tenantContext.getRequiredTenantId()}:url:${proxyUrl}`
  }

  getProxyAgent(proxyUrl: string, proxyId?: number, groupId?: number): HttpsProxyAgent<string> | SocksProxyAgent | https.Agent {
    const cacheKey = this.makeAgentCacheKey(proxyUrl, proxyId, groupId)
    const config = this.resolveEffectiveConfig(proxyId, groupId)
    const configHash = proxyPoolCore.computeTransportConfigHash(config)
    const cached = this.agentCache.get(cacheKey)
    if (cached && cached.configHash === configHash) return cached.agent

    if (cached) cached.agent.destroy()
    const fpOpts = this.tlsFingerprintService.toTlsConnectOptions(config.tlsFingerprintProfileId)
    const normalizedUrl = proxyPool.normalizeProxyUrl(proxyUrl)
    const hasFp = Object.keys(fpOpts).length > 0
    const isSocks = normalizedUrl.startsWith('socks')
    let agent: HttpsProxyAgent<string> | SocksProxyAgent | https.Agent
    if (isSocks) {
      const isTls = proxyPool.isSocksTlsUrl(normalizedUrl)
      agent = hasFp
        ? proxyPool.createSocksTlsFpAgent(normalizedUrl, fpOpts, config.socksTlsVerify)
        : isTls ? proxyPool.createSocksTlsAgent(normalizedUrl, fpOpts, config.socksTlsVerify) : new SocksProxyAgent(normalizedUrl, { timeout: config.socksTimeout })
    } else {
      agent = hasFp
        ? proxyPool.createHttpProxyTlsFpAgent(normalizedUrl, fpOpts)
        : new HttpsProxyAgent(normalizedUrl, { keepAlive: config.tcpKeepAlive, timeout: config.headersTimeout })
    }
    this.agentCache.set(cacheKey, { agent, configHash })
    return agent
  }

  getUndiciDispatcher(proxyUrl: string, proxyId?: number, groupId?: number, channelTlsFpOverride?: number): UndiciProxyAgent | UndiciAgent {
    const config = this.resolveEffectiveConfig(proxyId, groupId)
    // 渠道级 TLS 指纹覆写：优先于代理/分组/全局配置
    if (channelTlsFpOverride && channelTlsFpOverride !== 0) config.tlsFingerprintProfileId = channelTlsFpOverride
    const cacheKey = channelTlsFpOverride ? `${this.makeAgentCacheKey(proxyUrl, proxyId, groupId)}:fp${channelTlsFpOverride}` : this.makeAgentCacheKey(proxyUrl, proxyId, groupId)
    const configHash = proxyPoolCore.computeTransportConfigHash(config)
    const cached = this.undiciDispatcherCache.get(cacheKey)
    if (cached && cached.configHash === configHash) return cached.dispatcher

    if (cached) this.closeUndiciDispatcher(cached.dispatcher)

    const normalizedUrl = proxyPool.normalizeProxyUrl(proxyUrl)
    const isSocks = normalizedUrl.startsWith('socks')
    const dispatcher = isSocks
      ? this.createSocksDispatcher(normalizedUrl, config)
      : this.createHttpProxyDispatcher(proxyUrl, config)

    this.undiciDispatcherCache.set(cacheKey, { dispatcher, configHash })
    return dispatcher
  }

  private closeUndiciDispatcher(dispatcher: UndiciProxyAgent | UndiciAgent): void {
    const closable = dispatcher as (UndiciProxyAgent | UndiciAgent) & { close?: () => Promise<unknown>; destroy?: () => void }
    if (typeof closable.close === 'function') {
      closable.close().catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
      return
    }
    if (typeof closable.destroy === 'function') {
      try { closable.destroy() } catch (e) { this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)) }
    }
  }

  private createSocksDispatcher(proxyUrl: string, config: Required<proxyPool.TransportConfig>): UndiciAgent {
    const parsed = new URL(proxyUrl)
    const useTls = parsed.protocol === 'socks5+tls:'
    const proxyType: 4 | 5 = 5 // socks4 已移除，仅 socks5 家族
    const proxyHost = parsed.hostname
    const proxyPort = Number(parsed.port)
    if (!proxyPort) throw new Error(`SOCKS 代理 URL 缺少端口: ${proxyUrl}`)
    const userId = decodeURIComponent(parsed.username)
    const password = decodeURIComponent(parsed.password)
    const fpOpts = this.tlsFingerprintService.toTlsConnectOptions(config.tlsFingerprintProfileId)
    const upstreamConnector = buildConnector({
      maxCachedSessions: config.maxCachedSessions,
      allowH2: config.allowH2,
      ...fpOpts,
    })

    return new UndiciAgent({
      connections: config.connections,
      pipelining: config.pipelining,
      keepAliveTimeout: config.keepAliveTimeout,
      keepAliveMaxTimeout: config.keepAliveMaxTimeout,
      headersTimeout: config.headersTimeout,
      bodyTimeout: config.bodyTimeout,
      allowH2: config.allowH2,
      connect: async (opts, cb) => {
        try {
          const targetHost = opts.hostname
          const targetPort = opts.port ? Number(opts.port) : (opts.protocol === 'https:' ? 443 : 80)
          const destination = { host: targetHost, port: targetPort }
          const socket = useTls
            ? await proxyPool.connectSocksThroughTls(parsed, destination, { timeout: config.socksTimeout, rejectUnauthorized: config.socksTlsVerify ?? false })
            : (await SocksClient.createConnection({
                proxy: { host: proxyHost, port: proxyPort, type: proxyType, userId: userId || undefined, password: password || undefined },
                command: 'connect',
                destination,
                timeout: config.socksTimeout,
              })).socket
          socket.setNoDelay(config.tcpNoDelay)
          if (config.tcpKeepAlive) socket.setKeepAlive(true, config.tcpKeepAliveInitialDelay)
          if (opts.protocol === 'https:') {
            upstreamConnector({ ...opts, httpSocket: socket }, cb)
          } else {
            cb(null, socket)
          }
        } catch (err) {
          this.logger.warn(err instanceof Error ? (err.stack || err.message) : String(err))
          cb(err, null)
        }
      },
    })
  }

  private createHttpProxyDispatcher(proxyUrl: string, config: Required<proxyPool.TransportConfig>): UndiciProxyAgent {
    const fpOpts = this.tlsFingerprintService.toTlsConnectOptions(config.tlsFingerprintProfileId)
    const tlsOpts: Parameters<typeof buildConnector>[0] = {
      maxCachedSessions: config.maxCachedSessions,
      allowH2: config.allowH2,
      keepAlive: config.tcpKeepAlive,
      keepAliveInitialDelay: config.tcpKeepAlive ? config.tcpKeepAliveInitialDelay : undefined,
      ...fpOpts,
    }
    return new UndiciProxyAgent({
      uri: proxyUrl,
      connections: config.connections,
      pipelining: config.pipelining,
      keepAliveTimeout: config.keepAliveTimeout,
      keepAliveMaxTimeout: config.keepAliveMaxTimeout,
      headersTimeout: config.headersTimeout,
      bodyTimeout: config.bodyTimeout,
      allowH2: config.allowH2,
      requestTls: tlsOpts,
      proxyTls: tlsOpts,
    })
  }

  // ========== Agent 缓存失效 ==========

  private invalidateProxyAgents(proxyId: number): void {
    const pid = String(proxyId)
    for (const [key, entry] of this.undiciDispatcherCache) {
      const [pidStr] = key.split(':')
      if (pidStr === pid) {
        this.closeUndiciDispatcher(entry.dispatcher)
        this.undiciDispatcherCache.delete(key)
      }
    }
    for (const [key, entry] of this.agentCache) {
      const [pidStr] = key.split(':')
      if (pidStr === pid) {
        entry.agent.destroy()
        this.agentCache.delete(key)
      }
    }
  }

  private invalidateGroupAgents(groupId: number): void {
    const suffix = `:${groupId}`
    for (const [key, entry] of this.undiciDispatcherCache) {
      if (key.endsWith(suffix)) {
        this.closeUndiciDispatcher(entry.dispatcher)
        this.undiciDispatcherCache.delete(key)
      }
    }
    for (const [key, entry] of this.agentCache) {
      if (key.endsWith(suffix)) {
        entry.agent.destroy()
        this.agentCache.delete(key)
      }
    }
  }

  private invalidateAllAgents(): void {
    for (const entry of this.undiciDispatcherCache.values()) this.closeUndiciDispatcher(entry.dispatcher)
    this.undiciDispatcherCache.clear()
    for (const entry of this.agentCache.values()) entry.agent.destroy()
    this.agentCache.clear()
  }

  // ========== 全局传输配置 CRUD ==========

  private async loadGlobalTransportConfig(): Promise<void> {
    const rows = await tenantContext.runIgnore(() => this.configRepo.find({ where: { configKey: 'transport' } }))
    this.tenantTransportConfigs = new Map(rows.map(row => [row.tenantId, (row.configJson as proxyPool.TransportConfig) ?? {}]))
  }

  getTransportConfig(): proxyPool.TransportConfig {
    return { ...this.tenantTransportConfigs.get(tenantContext.isEnabled() ? tenantContext.getRequiredTenantId() : 0) }
  }

  async updateTransportConfig(partial: Partial<proxyPool.TransportConfig>): Promise<proxyPool.TransportConfig> {
    const tenantId = tenantContext.isEnabled() ? tenantContext.getRequiredTenantId() : 0
    const raw = { ...this.tenantTransportConfigs.get(tenantId), ...partial }
    if (raw.tlsFingerprintProfileId && raw.tlsFingerprintProfileId > 0 && !(await this.tlsFingerprintService.findById(raw.tlsFingerprintProfileId))) throw bizError('NOT_FOUND')
    const merged: proxyPool.TransportConfig = {}
    for (const [k, v] of Object.entries(raw)) {
      if (v !== null && v !== undefined) (merged as Record<string, unknown>)[k] = v
    }
    let row = await this.configRepo.findOne({ where: { configKey: 'transport', tenantId } })
    if (row) {
      row.configJson = merged
      row.updateTime = new Date()
      await this.configRepo.save(row)
    } else {
      row = this.configRepo.create({ createTime: new Date(), updateTime: new Date(), configKey: 'transport', configValue: '', description: '传输层配置', configJson: merged, tenantId })
      await this.configRepo.save(row)
    }
    this.tenantTransportConfigs.set(tenantId, merged)
    this.invalidateAllAgents()
    await this.publishConfigChanged()
    return merged
  }

  // ========== 分组管理（写路径：MySQL → Redis → PUBLISH） ==========

  async findAllGroups(): Promise<proxyEntities.ProxyGroup[]> {
    return this.groupRepo.find({ where: this.tenantWhere(), order: { sort: 'ASC', id: 'ASC' } })
  }

  async createGroup(data: Partial<proxyEntities.ProxyGroup>): Promise<proxyEntities.ProxyGroup> {
    if (data.transportConfig !== undefined) data.transportConfig = this.sanitizeTransportConfig(data.transportConfig)
    const profileId = data.transportConfig?.tlsFingerprintProfileId
    if (profileId && profileId > 0 && !(await this.tlsFingerprintService.findById(profileId))) throw bizError('NOT_FOUND')
    const saved = await this.groupRepo.save(this.groupRepo.create({ createTime: new Date(), updateTime: new Date(), ...data, tenantId: tenantContext.getRequiredTenantId() }))
    const groupCache = { id: saved.id, tenantId: saved.tenantId, name: saved.name, status: saved.status, transportConfig: saved.transportConfig ?? undefined }
    this.setGroupConfig(groupCache)
    if (saved.transportConfig) this.groupTransportConfigs.set(saved.id, saved.transportConfig)
    await this.redis.hset(proxyRedisKeys.ProxyPoolKeys.groups, String(saved.id), JSON.stringify(groupCache))
    await this.publishConfigChanged()
    return saved
  }

  async updateGroup(id: number, data: Partial<proxyEntities.ProxyGroup>): Promise<void> {
    const existing = await this.findGroupById(id)
    if (data.transportConfig !== undefined) data.transportConfig = this.sanitizeTransportConfig(data.transportConfig)
    const profileId = data.transportConfig?.tlsFingerprintProfileId
    if (profileId && profileId > 0 && !(await this.tlsFingerprintService.findById(profileId))) throw bizError('NOT_FOUND')
    await this.groupRepo.update({ id, ...this.tenantWhere() }, { ...data, id, tenantId: existing.tenantId, updateTime: new Date() })
    const group = await this.findGroupById(id)
    if (group) {
      const groupCache = { id: group.id, tenantId: group.tenantId, name: group.name, status: group.status, transportConfig: group.transportConfig ?? undefined }
      this.setGroupConfig(groupCache)
      if (group.transportConfig) {
        this.groupTransportConfigs.set(id, group.transportConfig)
      } else {
        this.groupTransportConfigs.delete(id)
      }
      await this.redis.hset(proxyRedisKeys.ProxyPoolKeys.groups, String(id), JSON.stringify(groupCache))
      // transport 配置变更：失效该分组所有代理的 agent
      if (data.transportConfig !== undefined) this.invalidateGroupAgents(id)
    }
    this.rebuildAllRouteTables()
    await this.publishConfigChanged()
  }

  // 分组写锁：deleteGroup 和 setProxyGroups 共享，消除跨资源并发竞态
  private async withGroupWriteLock<T>(fn: () => Promise<T>): Promise<T> {
    const lockKey = proxyRedisKeys.ProxyLockKeys.groupWriteLock
    const lockToken = `${SHARD_ID}:${Date.now()}`
    const acquired = await this.redis.set(lockKey, lockToken, 'PX', 10_000, 'NX')
    if (!acquired) throw new Error('分组操作正在进行中，请稍后重试')
    try {
      return await fn()
    } finally {
      await this.redis.eval(proxyRedisKeys.RELEASE_LOCK_LUA, 1, lockKey, lockToken).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }
  }

  async deleteGroup(id: number): Promise<void> {
    await this.withGroupWriteLock(async () => {
      await this.findGroupById(id)
      await this.relRepo.delete({ groupId: id, ...this.tenantWhere() })
      await this.groupRepo.delete({ id, ...this.tenantWhere() })
      const group = this.groupConfigs.get(id)
      if (group) this.tenantGroupIds.get(group.tenantId)?.delete(id)
      this.groupConfigs.delete(id)
      this.groupTransportConfigs.delete(id)
      this.invalidateGroupAgents(id)

      // 获取受影响的代理，更新其 groupIds（本地 + Redis）
      const affectedProxyIds = this.groupProxyIds.get(id)
      this.groupProxyIds.delete(id)

      const pipeline = this.redis.pipeline()
      pipeline.hdel(proxyRedisKeys.ProxyPoolKeys.groups, String(id))
      pipeline.del(proxyRedisKeys.ProxyPoolKeys.groupMembers(id))
      if (affectedProxyIds) {
        for (const proxyId of affectedProxyIds) {
          const config = this.proxyConfigs.get(proxyId)
          if (config) {
            config.groupIds = config.groupIds.filter(gid => gid !== id)
            pipeline.hset(proxyRedisKeys.ProxyPoolKeys.configs, String(proxyId), JSON.stringify(config))
          }
        }
      }
      await pipeline.exec()
      this.rebuildAllRouteTables()
      await this.publishConfigChanged()
    })
  }

  async getProxyGroupIds(proxyId: number): Promise<number[]> {
    await this.findById(proxyId)
    const rels = await this.relRepo.find({ where: { proxyId, ...this.tenantWhere() } })
    return rels.map(r => r.groupId)
  }

  async getProxiesGroupIds(proxyIds: number[]): Promise<Map<number, number[]>> {
    if (!Array.isArray(proxyIds) || !proxyIds.length) return new Map()
    const rels = await this.relRepo.find({ where: { proxyId: In(proxyIds), ...this.tenantWhere() } })
    const map = new Map<number, number[]>()
    for (const rel of rels) {
      if (!map.has(rel.proxyId)) map.set(rel.proxyId, [])
      map.get(rel.proxyId)!.push(rel.groupId)
    }
    return map
  }

  async setProxyGroups(proxyId: number, groupIds: number[]): Promise<void> {
    await this.withGroupWriteLock(async () => {
      // 锁内校验代理仍存在（防止与 delete 竞态产生幽灵代理）
      const proxyExists = await this.proxyRepo.count({ where: { id: proxyId, ...this.tenantWhere() } })
      if (!proxyExists) throw new Error(`代理 ${proxyId} 不存在`)

      // 锁内读旧分组（SSOT）+ 校验目标分组存在
      const oldRels = await this.relRepo.find({ where: { proxyId, ...this.tenantWhere() } })
      const oldGroupIds = oldRels.map(r => r.groupId)
      const uniqueIds = [...new Set(groupIds)]

      if (uniqueIds.length) {
        const existingGroups = await this.groupRepo.find({ where: { id: In(uniqueIds), ...this.tenantWhere() }, select: { id: true } })
        const existingIds = new Set(existingGroups.map(g => g.id))
        const invalidIds = uniqueIds.filter(gid => !existingIds.has(gid))
        if (invalidIds.length) throw new Error(`分组 ${invalidIds.join(', ')} 不存在`)
      }

      // MySQL: delete + insert
      await this.relRepo.delete({ proxyId, ...this.tenantWhere() })
      if (uniqueIds.length) {
        const now = new Date()
        const tenantId = tenantContext.getRequiredTenantId()
        const rels = uniqueIds.map(groupId => this.relRepo.create({ createTime: now, updateTime: now, proxyId, groupId, tenantId }))
        await this.relRepo.save(rels)
      }

      // 更新 L1 内存
      for (const gid of oldGroupIds) this.groupProxyIds.get(gid)?.delete(proxyId)
      for (const gid of uniqueIds) {
        if (!this.groupProxyIds.has(gid)) this.groupProxyIds.set(gid, new Set())
        this.groupProxyIds.get(gid)!.add(proxyId)
      }
      const config = this.proxyConfigs.get(proxyId)
      if (config) config.groupIds = uniqueIds

      // Redis: 只改这个 proxy 涉及的分组（SREM/SADD 原子操作）
      const pipeline = this.redis.pipeline()
      const removedGroups = oldGroupIds.filter(gid => !uniqueIds.includes(gid))
      const addedGroups = uniqueIds.filter(gid => !oldGroupIds.includes(gid))
      for (const gid of removedGroups) pipeline.srem(proxyRedisKeys.ProxyPoolKeys.groupMembers(gid), String(proxyId))
      for (const gid of addedGroups) pipeline.sadd(proxyRedisKeys.ProxyPoolKeys.groupMembers(gid), String(proxyId))
      if (config) pipeline.hset(proxyRedisKeys.ProxyPoolKeys.configs, String(proxyId), JSON.stringify(config))
      await pipeline.exec()
      this.rebuildAllRouteTables()
      await this.publishConfigChanged()
    })
  }

  async getGroupProxyIds(groupId: number): Promise<number[]> {
    await this.findGroupById(groupId)
    const rels = await this.relRepo.find({ where: { groupId, ...this.tenantWhere() } })
    return rels.map(r => r.proxyId)
  }

  // ========== 调试 ==========

  getMemoryUsage(): { proxies: number; agents: number; dirty: number } {
    return { proxies: this.proxyConfigs.size, agents: this.agentCache.size, dirty: this.statsDirty.size }
  }

  getRouteStats() {
    const contextKeys = new Set<string>()
    const ids = this.getAllProxyConfigs().map(p => p.id)
    const tenantId = this.tenantWhere().tenantId
    const groupIds = tenantId === undefined ? this.groupConfigs.keys() : (this.tenantGroupIds.get(tenantId) ?? [])
    let proxyStatesSize = 0
    for (const proxyId of ids) {
      for (const key of this.proxyStateKeys.get(proxyId) ?? []) {
        const state = this.proxyStates.get(key)
        if (!state) continue
        proxyStatesSize++
        contextKeys.add(state.contextKey)
      }
    }
    let routeTableSize = 0
    let fallbackTableSize = 0
    for (const groupId of groupIds) {
      routeTableSize += this.groupRouteKeys.get(groupId)?.size ?? 0
      if (this.fallbackTable.has(groupId)) fallbackTableSize++
    }
    return {
      workerId: WORKER_ID,
      version: this.localVersion,
      routeTableSize,
      fallbackTableSize,
      proxyStatesSize,
      contextKeys: Array.from(contextKeys),
    }
  }

  getProxyContextStats(proxyId: number) {
    if (!this.getProxyConfig(proxyId)) throw bizError('NOT_FOUND')
    const stats: Array<{ contextKey: string; weight: number; successRate: number; avgLatencyMs: number; circuitState: string; requests: number }> = []
    for (const key of this.proxyStateKeys.get(proxyId) ?? []) {
      const state = this.proxyStates.get(key)
      if (!state) continue
      const stats5m = state.window5m.getStats()
      stats.push({
        contextKey: state.contextKey,
        weight: state.weight,
        successRate: stats5m.successRate,
        avgLatencyMs: stats5m.avgLatency,
        circuitState: state.circuitBreaker.state,
        requests: stats5m.requests,
      })
    }
    return { workerId: WORKER_ID, stats }
  }

  // ========== ClickHouse flush ==========

  @Cron('*/10 * * * * *')
  async flushProxyStatsToClickHouse(): Promise<void> {
    if (this.isFlushingCh) return
    this.isFlushingCh = true
    try {
      const requestBatch = this.requestLogRing
      this.requestLogRing = []
      const switchBatch = this.switchLogBuffer
      this.switchLogBuffer = []

      if (requestBatch.length > 0) {
        try {
          await this.proxyStatsChService.insertRequestLogs(requestBatch)
        } catch (e: any) {
          this.logger.warn(`代理请求日志 CH flush 失败，回填 ${requestBatch.length} 条: ${e.message}`)
          this.requestLogRing = [...requestBatch, ...this.requestLogRing].slice(0, this.REQUEST_LOG_RING_LIMIT)
        }
      }
      if (switchBatch.length > 0) {
        try {
          await this.proxyStatsChService.insertSwitchLogs(switchBatch)
        } catch (e: any) {
          this.logger.warn(`切换日志 CH flush 失败，回填 ${switchBatch.length} 条: ${e.message}`)
          this.switchLogBuffer = [...switchBatch, ...this.switchLogBuffer].slice(0, this.SWITCH_LOG_BUFFER_LIMIT)
        }
      }
    } finally {
      this.isFlushingCh = false
    }
  }

  // ========== MySQL 增量回写 ==========

  @Cron('30 * * * * *')
  async syncProxyStatsToMySQL(): Promise<void> {
    if (this.mysqlDelta.size === 0) return
    // 把 withLock 的 isHeld() 透传进去：本回写是「非幂等累加」，锁中途丢了必须停手，见 flushMysqlDelta 注释
    const locked = await this.lockService.withLock(proxyRedisKeys.ProxyLockKeys.mysqlSync, async (lock) => {
      await this.flushMysqlDelta(lock)
    }, 30_000)
    if (locked === null) this.logger.debug('MySQL 回写: 未获取到锁，跳过')
  }

  // lock?.isHeld() 门禁 [人工决策-2026-08-05 12:18:44]：本方法的 UPDATE 是
  // `total_requests = total_requests + ?` 形式的**非幂等累加**，重复执行会重复计数。
  // withLock 的续租在「Lua 明确返 0」时只置 lost 标记并停续租，它无法中断已在执行的回调——
  // 所以「锁丢了就停手」必须由回调自己落实，否则本 worker 会把整批 UPDATE 做完，
  // 而另一端此刻已拿到新锁在跑同一批，统计翻倍。
  // 门禁放在每轮 UPDATE 之前（外部副作用发生点），剩余增量原样回填留给下一轮/持锁者，不丢数。
  // shutdown 路径 drainClickHouseSync 不受此约束：那是本进程独占的内存缓冲落盘，与分布式锁无关。
  private async flushMysqlDelta(lock?: { isHeld: () => boolean }): Promise<void> {
    if (this.mysqlDelta.size === 0) return
    const batch = this.mysqlDelta
    this.mysqlDelta = new Map()
    for (const [proxyId, delta] of batch) {
      // 锁已丢：停止后续 UPDATE，把未处理的增量回填，等下一轮（或已持锁的那一端）来做
      if (lock && !lock.isHeld()) {
        const cur = this.mysqlDelta.get(proxyId)
        if (cur) { cur.requests += delta.requests; cur.successes += delta.successes; cur.totalLatencyMs += delta.totalLatencyMs }
        else this.mysqlDelta.set(proxyId, delta)
        continue
      }
      try {
        const sampleAvg = delta.requests > 0 ? Math.round(delta.totalLatencyMs / delta.requests) : 0
        await this.proxyRepo.query(
          `UPDATE biz_proxy SET total_requests = total_requests + ?, success_requests = success_requests + ?, avg_latency_ms = CASE WHEN avg_latency_ms = 0 THEN ? ELSE ROUND(avg_latency_ms * 0.9 + ? * 0.1) END, update_time = NOW() WHERE id = ?`,
          [delta.requests, delta.successes, sampleAvg, sampleAvg, proxyId],
        )
      } catch (e: any) {
        this.logger.warn(`代理 ${proxyId} MySQL 回写失败，回填增量: ${e.message}`)
        const cur = this.mysqlDelta.get(proxyId)
        if (cur) { cur.requests += delta.requests; cur.successes += delta.successes; cur.totalLatencyMs += delta.totalLatencyMs }
        else this.mysqlDelta.set(proxyId, delta)
      }
    }
  }

  // shutdown 专用：同步写入 ClickHouse，等待确认落盘。分开 try 保证两批独立。
  private async drainClickHouseSync(): Promise<void> {
    const requestBatch = this.requestLogRing
    this.requestLogRing = []
    const switchBatch = this.switchLogBuffer
    this.switchLogBuffer = []
    if (requestBatch.length > 0) {
      try {
        await this.proxyStatsChService.insertRequestLogsSync(requestBatch)
      } catch (e: any) {
        console.error(e); this.logger.error(`shutdown 请求日志落盘失败 (${requestBatch.length} 条丢失): ${e.message}`)
      }
    }
    if (switchBatch.length > 0) {
      try {
        await this.proxyStatsChService.insertSwitchLogsSync(switchBatch)
      } catch (e: any) {
        console.error(e); this.logger.error(`shutdown 切换日志落盘失败 (${switchBatch.length} 条丢失): ${e.message}`)
      }
    }
  }
}
