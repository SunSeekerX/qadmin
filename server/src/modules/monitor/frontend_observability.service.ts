import { BadRequestException, ForbiddenException, Injectable, Logger, OnModuleDestroy, OnModuleInit } from '@nestjs/common'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { InjectRepository } from '@nestjs/typeorm'
import { Repository } from 'typeorm'
import Redis from 'ioredis'
import { createHash, randomUUID } from 'node:crypto'

import { env } from 'src/common/env'
import { ClickHouseService } from 'src/shared/clickhouse.service'
import * as redisKeys from 'src/modules/sys_redis_keys'
import { MonFrontendAlert, MonFrontendConfig } from './monitor.entities'
import { MonFrontendQueryDto } from './monitor.dto'
import * as rules from './frontend_observability_rules'

const keys = redisKeys.FrontendObservabilityKeys
const RAW = 'mon_frontend_event'
const HOURLY = 'mon_frontend_hourly'
const COMMITS = 'mon_frontend_hour_commit'
const HOUR = 3600000
const dimensions = ['project', 'app', 'environment', 'release', 'route', 'action', 'metric', 'device', 'browser', 'page_size']
const quote = (value: string) => '`' + value + '`'
const DIMENSIONS = dimensions.map(quote).join(',')
// Redis state can be rebuilt independently of retained CH snapshots. Epoch-based versions
// remain newer after a counter reset, and the increment handles same-millisecond writers.
const markDirtyLua = "local t=redis.call('TIME'); local now=tonumber(t[1])*1000+math.floor(tonumber(t[2])/1000); local revision=math.max(now,tonumber(redis.call('GET',KEYS[2]) or '0')+1); redis.call('SET',KEYS[2],revision); for i=1,#ARGV do redis.call('ZADD',KEYS[1],revision,ARGV[i]) end; return revision"
const releaseLua = "if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('DEL',KEYS[1]) end return 0"
const cleanDirtyLua = "local current=redis.call('ZSCORE',KEYS[1],ARGV[1]); if current and tonumber(current)<=tonumber(ARGV[2]) then return redis.call('ZREM',KEYS[1],ARGV[1]) end return 0"
const bucketSql = "if(value=0,0,1+toUInt32(floor(log(1+value*if(metric='CLS',1000,1))/log(1.01))))"
const quantileSql = (fraction: number) => `least(max,if(histogram.1[indexOf(arrayCumSum(histogram.2),arrayFirst(x -> x >= ceil(count*${fraction}),arrayCumSum(histogram.2)))]=0,0,(pow(1.01,histogram.1[indexOf(arrayCumSum(histogram.2),arrayFirst(x -> x >= ceil(count*${fraction}),arrayCumSum(histogram.2)))])-1)/if(metric='CLS',1000,1)))`
const percentilesSql = `${quantileSql(0.5)} AS p50,${quantileSql(0.75)} AS p75,${quantileSql(0.95)} AS p95`
type Histogram = [number, number][]
interface SnapshotGroup {
  project: string; app: string; environment: string; release: string; route: string; action: string; metric: string; device: string; browser: string
  count: number; max: number; histogram: Histogram; error_count: number
}
interface MetricRow { route?: string; action?: string; metric: string; release?: string; device?: string; browser?: string; pageSize?: number; page_size?: number; count: number; errorCount?: number; p50?: number; p75: number; p95: number; max?: number; poorCount?: number; hour?: string }
export interface AlertRow { project: string; app: string; environment: string; route: string; action: string; metric: string; pageSize: number; count: number; p75: number; threshold: number; state: 'breach' | 'healthy'; windowEnd: string; windows: number }

export const frontendHistogramQuantile = (histogram: Histogram, fraction: number, maximum: number, metric: string): number => {
  const total = histogram.reduce((sum, row) => sum + row[1], 0)
  let cumulative = 0
  for (const [bucket, count] of [...histogram].sort((left, right) => left[0] - right[0])) {
    cumulative += count
    if (cumulative >= Math.ceil(total * fraction)) return Math.min(maximum, bucket === 0 ? 0 : (Math.pow(1.01, bucket) - 1) / (metric === 'CLS' ? 1000 : 1))
  }
  return 0
}

@Injectable()
export class FrontendObservabilityService implements OnModuleInit, OnModuleDestroy {
  private readonly logger = new Logger(FrontendObservabilityService.name)
  private config: rules.FrontendConfig | null = null
  private configAt = 0
  private configGeneration = 0
  private timer: ReturnType<typeof setInterval> | null = null
  private work: Promise<void> | null = null
  private closed = false

  constructor(
    @InjectRepository(MonFrontendConfig) private readonly configs: Repository<MonFrontendConfig>,
    @InjectRedis() private readonly redis: Redis,
    private readonly ch: ClickHouseService,
    @InjectRepository(MonFrontendAlert) private readonly alertRecords: Repository<MonFrontendAlert>,
  ) {}

  onModuleInit() {
    if (env.disableCron) return
    this.timer = setInterval(() => {
      if (!this.closed && !this.work) this.work = this.maintain().catch(error => this.logger.error('前端性能维护失败', error)).finally(() => { this.work = null })
    }, 10000)
  }

  async onModuleDestroy() {
    this.closed = true
    if (this.timer) clearInterval(this.timer)
    await this.work
  }

  async getConfig(force = false): Promise<rules.FrontendConfig> {
    if (!force && this.config && Date.now() - this.configAt < 10000) return this.config
    const generation = this.configGeneration
    const record = await this.configs.findOneBy({ id: 1 })
    const config = record ? rules.validateFrontendConfig(record.config) : rules.defaultFrontendConfig()
    if (generation === this.configGeneration) { this.config = config; this.configAt = Date.now() }
    return this.config ?? config
  }

  async saveConfig(input: unknown): Promise<rules.FrontendConfig> {
    let config: rules.FrontendConfig
    try { config = rules.validateFrontendConfig(input) } catch (error) { throw new BadRequestException(error.message) }
    const record = await this.configs.findOneBy({ id: 1 })
    await this.configs.save(this.configs.create({ ...record, id: 1, config, updateTime: new Date(), ...(!record ? { createTime: new Date() } : {}) }))
    this.configGeneration++
    this.config = config
    this.configAt = Date.now()
    return config
  }

  async ingest(input: unknown, origin: string, ownOrigin: string) {
    let batch: rules.FrontendBatch
    try { batch = rules.validateFrontendBatch(input) } catch (error) { throw new BadRequestException(error.message) }
    const config = await this.getConfig()
    if (!rules.frontendOriginAllowed(config, batch.project, origin, ownOrigin)) throw new ForbiddenException('此项目或来源未开启前端性能采集')
    const rows = batch.events.map(event => ({
      occurred_at: new Date(event.occurredAt).toISOString(), updated_at: event.updatedAt, id: event.id,
      project: batch.project, app: batch.app, environment: batch.environment, release: batch.release, session_id: batch.sessionId,
      metric: event.metric, value: event.value, sample_class: event.sampleClass, sample_rate: event.sampleRate,
      route: event.route, action: event.action, device: event.device, browser: event.browser, page_size: event.pageSize,
      status: event.status, request_id: event.requestId, trace_id: event.traceId, payload: JSON.stringify(event),
    }))
    try {
      await this.ch.insert(RAW, rows, 8000)
      const hours = [...new Set(batch.events.map(event => String(Math.floor(event.occurredAt / HOUR) * 3600)))]
      await this.redis.eval(markDirtyLua, 2, keys.dirty, keys.revision, ...hours)
      return { accepted: rows.length }
    } catch (error) { this.logger.error(`前端性能接收失败 project=${batch.project}`, error); throw error }
  }

  private filters(query: MonFrontendQueryDto, params: Record<string, unknown>): string {
    const clauses: string[] = []
    for (const field of ['project', 'app', 'environment', 'route', 'action', 'metric', 'release', 'device', 'browser']) {
      if (query[field]) { params[field] = query[field]; clauses.push(`${quote(field)}={${field}:String}`) }
    }
    if (query.pageSize != null) { params.pageSize = query.pageSize; clauses.push('page_size={pageSize:UInt16}') }
    return clauses.length ? clauses.join(' AND ') : '1'
  }

  async events(query: MonFrontendQueryDto) {
    if (query.hours > 720) throw new BadRequestException('性能明细仅保留 30 天,更久趋势请查询小时聚合')
    if (query.sort && !['occurredAt', 'value'].includes(query.sort)) throw new BadRequestException('明细排序字段无效')
    const params: Record<string, unknown> = { start: new Date(Date.now() - query.hours * HOUR).toISOString(), end: new Date().toISOString(), limit: query.limit, offset: (query.page - 1) * query.limit }
    let where = this.filters(query, params) + ' AND occurred_at >= parseDateTime64BestEffort({start:String}) AND occurred_at <= parseDateTime64BestEffort({end:String})'
    if (query.sampleClass) { where += ' AND sample_class={sampleClass:String}'; params.sampleClass = query.sampleClass }
    const order = query.order === 'asc' ? 'ASC' : 'DESC', sort = query.sort === 'value' ? 'value' : 'occurred_at'
    const [rows, totals] = await Promise.all([
      this.ch.query<{ payload: string; project: string; app: string; environment: string; release: string; sessionId: string }>(`SELECT payload,project,app,environment,release,session_id AS sessionId FROM ${RAW} FINAL WHERE ${where} ORDER BY ${sort} ${order},occurred_at ${order},id ${order},project,app,environment LIMIT {limit:UInt32} OFFSET {offset:UInt32}`, params),
      this.ch.query<{ total: string }>(`SELECT count() AS total FROM ${RAW} FINAL WHERE ${where}`, params),
    ])
    return { rows: rows.map(row => ({ ...JSON.parse(row.payload), project: row.project, app: row.app, environment: row.environment, release: row.release, sessionId: row.sessionId })), total: Number(totals[0]?.total ?? 0) }
  }

  private snapshotSource(query: MonFrontendQueryDto, params: Record<string, unknown>): string {
    // 仅查询最后完整提交的小时版本,原生维度先在 CH 过滤,不下载全项目 JSON 快照.
    params.startHour = Math.floor((Date.now() - query.hours * HOUR) / HOUR) * 3600
    params.endHour = Math.floor(Date.now() / HOUR) * 3600
    return `SELECT h.hour AS hour,${dimensions.map(field => 'h.' + quote(field) + ' AS ' + quote(field)).join(',')},h.count AS n,h.error_count AS failures,h.maximum AS maximum,h.buckets AS buckets,h.counts AS counts FROM ${HOURLY} AS h FINAL INNER JOIN (SELECT hour,revision FROM ${COMMITS} FINAL WHERE hour>=toDateTime({startHour:UInt32},'UTC') AND hour<=toDateTime({endHour:UInt32},'UTC')) AS c ON h.hour=c.hour AND h.revision=c.revision WHERE h.hour>=toDateTime({startHour:UInt32},'UTC') AND h.hour<=toDateTime({endHour:UInt32},'UTC') AND ${this.filters(query, params)}`
  }

  private aggregateSource(source: string, group: string): string {
    return `SELECT ${group},sum(n) AS count,sum(failures) AS errorCount,max(maximum) AS max,sumMap(buckets,counts) AS histogram FROM (${source}) GROUP BY ${group}`
  }

  async summary(query: MonFrontendQueryDto) {
    if (query.sort && !['p75', 'p95', 'count', 'max', 'poorCount', 'errorCount', 'errorRate', 'pageSize'].includes(query.sort)) throw new BadRequestException('汇总排序字段无效')
    const config = await this.getConfig(), params: Record<string, unknown> = { limit: query.limit, offset: (query.page - 1) * query.limit }
    const source = this.snapshotSource(query, params)
    const grouped = this.aggregateSource(source, DIMENSIONS)
    const thresholdCases: string[] = []
    for (const [metric, value] of Object.entries(config.alerts.thresholds)) {
      const key = 'threshold' + thresholdCases.length
      params[key] = value
      thresholdCases.push(`metric='${metric}',{${key}:Float64}`)
    }
    const threshold = thresholdCases.length ? `multiIf(${thresholdCases.join(',')},1e100)` : '1e100'
    const poor = `arraySum(arrayMap((bucket,n) -> if(least(max,if(bucket=0,0,(pow(1.01,bucket)-1)/if(metric='CLS',1000,1)))>${threshold},n,0),histogram.1,histogram.2)) AS poorCount`
    const sort = query.sort ?? 'p95', order = query.order === 'asc' ? 'ASC' : 'DESC'
    const [rows, totals, trend, releases, alerts, pendingHours, rollupErrors] = await Promise.all([
      this.ch.query<MetricRow>(`SELECT ${DIMENSIONS},page_size AS pageSize,count,errorCount,if(metric='http',errorCount/count,NULL) AS errorRate,max,${percentilesSql},${poor} FROM (${grouped}) ORDER BY ${sort} ${order},${DIMENSIONS} LIMIT {limit:UInt32} OFFSET {offset:UInt32}`, params),
      this.ch.query<{ total: string }>(`SELECT count() AS total FROM (${grouped})`, params),
      this.ch.query<MetricRow & { hourLabel: string }>(`SELECT project,app,environment,page_size AS pageSize,formatDateTime(hour,'%Y-%m-%dT%H:%i:%SZ','UTC') AS hourLabel,metric,count,errorCount,${percentilesSql} FROM (${this.aggregateSource(source, 'project,app,environment,page_size,hour,metric')}) ORDER BY hour,project,app,environment,metric,page_size LIMIT 60001`, params),
      this.ch.query<MetricRow>(`SELECT project,app,environment,page_size AS pageSize,release,metric,count,errorCount,${percentilesSql} FROM (${this.aggregateSource(source, 'project,app,environment,page_size,release,metric')}) ORDER BY count DESC,project,app,environment,release,metric,page_size LIMIT 201`, params),
      this.alerts(config, query),
      this.redis.zcard(keys.dirty),
      this.redis.hgetall(keys.rollupErrors),
    ])
    const numeric = (row: MetricRow) => { const { page_size, ...rest } = row; return { ...rest, count: Number(row.count), errorCount: row.metric === 'http' ? Number(row.errorCount ?? 0) : null, errorRate: row.metric === 'http' ? Number(row.errorCount ?? 0) / Number(row.count) : null, ...(row.pageSize != null ? { pageSize: Number(row.pageSize) } : {}), ...(row.poorCount != null ? { poorCount: Number(row.poorCount) } : {}) } }
    return { rows: rows.map(numeric), total: Number(totals[0]?.total ?? 0), trend: trend.slice(0, 60000).map(row => { const { hourLabel, ...rest } = row; return numeric({ ...rest, hour: hourLabel }) }), releases: releases.slice(0, 200).map(numeric), alerts,
      capabilities: { rawRetentionDays: 30, hourlyRetentionDays: 180, rawMaxHours: 720, histogramRelativeError: 0.01, histogramResolutionMs: 0.01, clsResolution: 0.00001, source: 'hourly_baseline', aggregationIntervalSeconds: 10, aggregationLagSeconds: null, pendingHours, trendTruncated: trend.length > 60000, releaseTruncated: releases.length > 200, rollupErrors: Object.entries(rollupErrors).sort(([left], [right]) => Number(right) - Number(left)).map(([hour, error]) => ({ hour: new Date(Number(hour) * 1000).toISOString(), error })), timeRange: 'utc_hour_buckets' } }
  }

  private async maintain() {
    const token = randomUUID()
    if (await this.redis.set(keys.lease, token, 'EX', 60, 'NX') !== 'OK') return
    try {
      try { await this.rebuildHour() } catch (error) { this.logger.error('重建前端性能小时失败,保留待处理小时并继续其他任务', error) }
      if (await this.redis.get(keys.lease) === token) await this.publishAlerts(token)
      if (await this.redis.get(keys.lease) === token) await this.cleanupSnapshots()
    } finally { await this.redis.eval(releaseLua, 1, keys.lease, token) }
  }

  private async cleanupSnapshots() {
    const round = String(Math.floor(Date.now() / HOUR))
    if (await this.redis.get(keys.cleanupRound) === round) return
    await this.redis.set(keys.cleanupRound, round, 'EX', redisKeys.FrontendObservabilityRedisKeyTTL.CLEANUP_ROUND)
    try {
      const rows = await this.ch.query<{ bucketHour: number; committedRevision: string }>(`SELECT toUnixTimestamp(h.hour) AS bucketHour,c.revision AS committedRevision FROM ${HOURLY} AS h INNER JOIN (SELECT hour,revision FROM ${COMMITS} FINAL) AS c ON h.hour=c.hour WHERE h.revision<c.revision AND h.hour<toStartOfHour(now()) AND h.hour>=now()-INTERVAL 30 DAY GROUP BY h.hour,c.revision ORDER BY h.hour DESC LIMIT 24`)
      if (!rows.length) return
      const params: Record<string, unknown> = {}, clauses: string[] = []
      rows.forEach((row, index) => {
        params['hour' + index] = Number(row.bucketHour); params['revision' + index] = row.committedRevision
        clauses.push(`(hour=toDateTime({hour${index}:UInt32},'UTC') AND revision<{revision${index}:UInt64})`)
      })
      // 只删除固定已提交 revision 之前的版本,不删除并发构建中更高的 revision.
      await this.ch.command(`DELETE FROM ${HOURLY} WHERE ${clauses.join(' OR ')} SETTINGS lightweight_deletes_sync=0`, { params, signal: AbortSignal.timeout(8000) })
    } catch (error) { this.logger.error('清理前端性能冗余小时版本失败', error) }
  }

  async rebuildHour() {
    const [pending, retries, errors] = await Promise.all([
      this.redis.zrange(keys.dirty, 0, 1023, 'WITHSCORES'), this.redis.zrange(keys.retry, 0, 1023, 'WITHSCORES'), this.redis.hkeys(keys.rollupErrors),
    ])
    const retryAt = new Map<string, number>()
    for (let index = 0; index < retries.length; index += 2) retryAt.set(retries[index], Number(retries[index + 1]))
    const expiredErrors = errors.filter(hour => Number(hour) < Date.now() / 1000 - 31 * 86400)
    if (expiredErrors.length) await this.redis.hdel(keys.rollupErrors, ...expiredErrors)
    let selected = -1
    for (let index = 0; index < pending.length; index += 2) if ((retryAt.get(pending[index]) ?? 0) <= Date.now() / 1000) { selected = index; break }
    if (selected < 0) return
    const hour = Number(pending[selected]), revision = Number(pending[selected + 1])
    if (!Number.isSafeInteger(hour) || !Number.isSafeInteger(revision) || hour % 3600 !== 0) throw new Error('性能聚合小时标记无效')
    if (hour < Date.now() / 1000 - 30 * 86400) {
      await this.redis.hset(keys.rollupErrors, String(hour), '明细已超出 30 天保留期,无法重建该小时')
      await this.redis.expire(keys.rollupErrors, redisKeys.FrontendObservabilityRedisKeyTTL.ROLLUP_ERRORS)
      await this.redis.zrem(keys.dirty, String(hour)); await this.redis.zrem(keys.retry, String(hour))
      this.logger.error(`性能小时明细已过期,终止重建 hour=${hour}`)
      return
    }
    try {
      await this.rebuildSelectedHour(hour, revision)
      await this.redis.zrem(keys.retry, String(hour)); await this.redis.hdel(keys.rollupErrors, String(hour))
    } catch (error) {
      await this.redis.zadd(keys.retry, Math.floor(Date.now() / 1000) + 60, String(hour))
      await this.redis.hset(keys.rollupErrors, String(hour), String(error.message ?? error).slice(0, 256))
      await this.redis.expire(keys.rollupErrors, redisKeys.FrontendObservabilityRedisKeyTTL.ROLLUP_ERRORS)
      throw error
    }
  }

  private async rebuildSelectedHour(hour: number, revision: number) {
    const rows = await this.ch.query<Record<string, string | number>>(`SELECT ${DIMENSIONS},${bucketSql} AS bucket,count() AS n,countIf(metric='http' AND (status=0 OR status>=400 OR JSONExtractString(payload,'attribution','phase')='error')) AS failures,max(value) AS maximum FROM ${RAW} FINAL WHERE occurred_at>=toDateTime({hour:UInt32},'UTC') AND occurred_at<toDateTime({end:UInt32},'UTC') AND sample_class='baseline' GROUP BY ${DIMENSIONS},bucket LIMIT 100001`, { hour, end: hour + 3600 })
    if (rows.length > 100000) throw new Error('前端性能单小时聚合超过 100000 个直方图分桶')
    const groups = new Map<string, SnapshotGroup>()
    for (const row of rows) {
      const key = dimensions.map(field => row[field]).join('\u0000')
      let group = groups.get(key)
      if (!group) {
        if (groups.size >= 10000) throw new Error('前端性能单小时维度超过 10000 组')
        group = Object.fromEntries(dimensions.map(field => [field, row[field]])) as unknown as SnapshotGroup
        group.count = 0; group.max = 0; group.histogram = []; group.error_count = 0
        groups.set(key, group)
      }
      group.count += Number(row.n); group.error_count += Number(row.failures); group.max = Math.max(group.max, Number(row.maximum)); group.histogram.push([Number(row.bucket), Number(row.n)])
    }
    const hourTime = new Date(hour * 1000).toISOString()
    const snapshots = [...groups.values()].map(group => {
      const { max, histogram, ...fields } = group
      histogram.sort((left, right) => left[0] - right[0])
      return { hour: hourTime, revision, ...fields, maximum: max, buckets: histogram.map(row => row[0]), counts: histogram.map(row => row[1]) }
    })
    if (Buffer.byteLength(JSON.stringify(snapshots)) > 16 * 1024 * 1024) throw new Error('前端性能单小时快照超过 16 MiB')
    await this.ch.insert(HOURLY, snapshots, 8000)
    await this.ch.insert(COMMITS, [{ hour: hourTime, revision }], 8000)
    await this.redis.eval(cleanDirtyLua, 1, keys.dirty, String(hour), String(revision))
  }

  async alerts(config: rules.FrontendConfig, query?: MonFrontendQueryDto): Promise<AlertRow[]> {
    if (!config.enabled || !config.alerts.enabled) return []
    const windowSeconds = config.alerts.windowMinutes * 60, end = Math.floor(Date.now() / 1000 / windowSeconds) * windowSeconds
    const params: Record<string, unknown> = { end, start: end - config.alerts.consecutiveWindows * windowSeconds, window: windowSeconds }
    const filters = query ? this.filters(query, params) : "environment='production'"
    const rows = await this.ch.query<AlertRow & { bucket: number; window: number; n: number; maximum: number }>(`SELECT project,app,environment,route,action,metric,page_size AS pageSize,intDiv(toUnixTimestamp(occurred_at),{window:UInt32})*{window:UInt32} AS window,${bucketSql} AS bucket,count() AS n,max(value) AS maximum FROM ${RAW} FINAL WHERE sample_class='baseline' AND occurred_at>=toDateTime({start:UInt32},'UTC') AND occurred_at<toDateTime({end:UInt32},'UTC') AND ${filters} GROUP BY project,app,environment,route,action,metric,page_size,window,bucket LIMIT 100001`, params)
    if (rows.length > 100000) throw new Error('前端性能告警窗口维度超过上限')
    const groups = new Map<string, { row: AlertRow; windows: Map<number, { histogram: Histogram; maximum: number; count: number }> }>()
    for (const row of rows) {
      const threshold = config.alerts.thresholds[row.metric]
      if (threshold == null || !config.projects.some(project => project.id === row.project && project.enabled)) continue
      const key = [row.project, row.app, row.environment, row.route, row.action, row.metric, row.pageSize].join('\u0000')
      let group = groups.get(key)
      if (!group) {
        group = { row: { project: row.project, app: row.app, environment: row.environment, route: row.route, action: row.action, metric: row.metric, pageSize: Number(row.pageSize), threshold, count: 0, p75: 0, state: 'healthy', windowEnd: new Date(end * 1000).toISOString(), windows: config.alerts.consecutiveWindows }, windows: new Map() }
        groups.set(key, group)
      }
      const bucket = group.windows.get(Number(row.window)) ?? { histogram: [], maximum: 0, count: 0 }
      bucket.histogram.push([Number(row.bucket), Number(row.n)])
      bucket.count += Number(row.n); bucket.maximum = Math.max(bucket.maximum, Number(row.maximum)); group.windows.set(Number(row.window), bucket)
    }
    const results: AlertRow[] = []
    for (const group of groups.values()) {
      if (group.windows.size !== config.alerts.consecutiveWindows) continue
      const windows = [...group.windows.values()]
      if (windows.some(window => window.count < config.alerts.minSamples)) continue
      const values = windows.map(window => frontendHistogramQuantile(window.histogram, 0.75, window.maximum, group.row.metric))
      if (values.every(value => value > group.row.threshold)) group.row.state = 'breach'
      else if (!values.every(value => value <= group.row.threshold)) continue
      group.row.count = windows.reduce((sum, window) => sum + window.count, 0)
      group.row.p75 = Math.max(...values)
      results.push(group.row)
    }
    const identity = (row: AlertRow) => [row.project, row.app, row.environment, row.route, row.action, row.metric, row.pageSize].join('\u0000')
    return results.sort((left, right) => identity(left) < identity(right) ? -1 : identity(left) > identity(right) ? 1 : 0)
  }

  private async publishAlerts(token: string) {
    const config = await this.getConfig()
    if (!config.enabled || !config.alerts.enabled) return
    const end = Math.floor(Date.now() / (config.alerts.windowMinutes * 60000))
    const signature = [String(config.alerts.enabled), config.alerts.windowMinutes, config.alerts.minSamples, config.alerts.consecutiveWindows, Object.entries(config.alerts.thresholds).sort(([left], [right]) => left < right ? -1 : left > right ? 1 : 0).map(([metric, value]) => metric + '=' + value).join(','), config.projects.filter(project => project.enabled).map(project => project.id).sort().join(',')].join(';')
    const stateRound = createHash('sha256').update(signature).digest('hex') + ':' + end
    const round = stateRound + ':' + (await this.redis.get(keys.revision) ?? '0')
    if (await this.redis.get(keys.alertRound) === round) return
    const states = await this.redis.hgetall(keys.alertStates)
    const oldest = Object.keys(states).sort((left, right) => Number(states[left].split(':').at(-1)) - Number(states[right].split(':').at(-1)))
    const expired = new Set(oldest.filter(key => Number(states[key].split(':').at(-1)) < Date.now() / 1000 - 31 * 86400))
    if (oldest.length - expired.size >= 10000) for (const key of oldest.slice(0, Math.max(1000, oldest.length - 9000))) expired.add(key)
    if (expired.size) { await this.redis.hdel(keys.alertStates, ...expired); for (const key of expired) delete states[key] }
    const stateOrder = oldest.filter(key => !expired.has(key))
    for (const row of await this.alerts(config)) {
      if (!await this.redis.eval("if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('EXPIRE',KEYS[1],60) end return 0", 1, keys.lease, token)) return
      const key = createHash('sha256').update([row.project, row.app, row.environment, row.route, row.action, row.metric, row.pageSize].join('\u0000')).digest('hex').slice(0, 32)
      const statePrefix = stateRound + ':' + row.state + ':'
      if (states[key]?.startsWith(statePrefix)) continue
      const state = statePrefix + Math.floor(Date.now() / 1000)
      if (!(key in states)) {
        if (stateOrder.length >= 10000) {
          const evicted = stateOrder.splice(0, 1000)
          await this.redis.hdel(keys.alertStates, ...evicted)
          for (const id of evicted) delete states[id]
        }
        stateOrder.push(key)
      }
      const previous = await this.alertRecords.findOneBy({ id: key })
      if (row.state === 'breach' || previous) {
        await this.alertRecords.upsert({ id: key, state: row.state, payload: row, updatedAt: new Date() }, ['id'])
      }
      await this.redis.hset(keys.alertStates, key, state)
      await this.redis.expire(keys.alertStates, redisKeys.FrontendObservabilityRedisKeyTTL.ROLLUP_ERRORS)
      states[key] = state
    }
    await this.redis.eval("if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('SET',KEYS[2],ARGV[2],'EX',86400) end return 0", 2, keys.lease, keys.alertRound, token, round)
    const old = await this.alertRecords.createQueryBuilder('a').select('a.id').where('a.state = :state AND a.updated_at < :before', { state: 'healthy', before: new Date(Date.now() - 30 * 86400000) }).orderBy('a.updated_at', 'ASC').addOrderBy('a.id', 'ASC').take(1000).getMany()
    if (old.length) await this.alertRecords.createQueryBuilder().delete().whereInIds(old.map(row => row.id)).andWhere('state = :state AND updated_at < :before', { state: 'healthy', before: new Date(Date.now() - 30 * 86400000) }).execute()
  }

  async alertHistory(query: MonFrontendQueryDto) {
    const builder = this.alertRecords.createQueryBuilder('a')
    // JSON fields are a fixed allowlist; no caller-controlled SQL identifiers.
    for (const field of ['project', 'app', 'environment']) {
      if (query[field]) builder.andWhere(`JSON_UNQUOTE(JSON_EXTRACT(\`a\`.\`payload\`, '$.${field}')) = :${field}`, { [field]: query[field] })
    }
    if (query.state) builder.andWhere('a.state = :state', { state: query.state })
    const [records, total] = await builder.orderBy('a.updated_at', 'DESC').addOrderBy('a.id', 'ASC').skip((query.page - 1) * query.limit).take(query.limit).getManyAndCount()
    return { rows: records.map(row => ({ ...row.payload, id: row.id, updatedAt: row.updatedAt.toISOString() })), total }
  }
}
