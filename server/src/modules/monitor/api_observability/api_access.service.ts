import { BadRequestException, Injectable, Logger, OnModuleInit, OnModuleDestroy, ServiceUnavailableException } from '@nestjs/common'
import { InjectDataSource } from '@nestjs/typeorm'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { DataSource } from 'typeorm'
import Redis from 'ioredis'
import { Request, Response, NextFunction } from 'express'
import { randomUUID } from 'node:crypto'
import { performance } from 'node:perf_hooks'

import * as access from 'src/common/api_access'
import { env } from 'src/common/env'
import { WORKER_ID } from 'src/common/constants'
import { attachRedisConnLog } from 'src/common/redis_conn_log'
import { scrubSensitiveData } from 'src/common/log_scrub'
import { getReqIP } from 'src/common/api_log_context'
import { ApiAccessKeys } from 'src/modules/sys_redis_keys'
import { ClickHouseService } from 'src/shared/clickhouse.service'
import { ApiAccessConfigEntity } from './api_access_config.entity'
import * as dtos from './api_log.dto'

const TABLE = 'mon_api_access_log'
const MAX_BUFFER = 5000
const BATCH_SIZE = 200
const RETENTION_HOURS = 2160

interface ApiAccessRow {
  event_time: string
  request_params: string
  user_id: number
  event_id: string
  runtime: string
  worker_id: string
  method: string
  path: string
  route: string
  query: string
  status_code: number
  duration_ms: number
  threshold_ms: number
  is_slow: number
  exemption: string
  aborted: number
  client_ip: string
  user_agent: string
  trace_id: string
  client_request_id: string
}

interface AccessCursor { timestamp: number; eventId: string; duration: number; sort: string }

@Injectable()
export class ApiAccessService implements OnModuleInit, OnModuleDestroy {
  private readonly logger = new Logger(ApiAccessService.name)
  private readonly buffer: ApiAccessRow[] = []
  private flushing: Promise<void> | null = null
  private refreshing: Promise<access.ApiAccessConfig> | null = null
  private subscriber: Redis
  private flushTimer: ReturnType<typeof setInterval>
  private configTimer: ReturnType<typeof setInterval>
  private closed = false
  private retryAt = 0
  private overflowLogAt = 0
  private dropped = 0
  private configVersion = 0

  constructor(
    @InjectDataSource() private readonly db: DataSource,
    @InjectRedis() private readonly redis: Redis,
    private readonly ch: ClickHouseService,
  ) {}

  async onModuleInit(): Promise<void> {
    await this.getConfig()
    this.subscriber = this.redis.duplicate()
    attachRedisConnLog(this.subscriber, 'api-access-config')
    this.subscriber.on('error', (error) => this.logger.error('API 访问配置订阅失败', error.stack))
    await this.subscriber.subscribe(ApiAccessKeys.configUpdatedChannel)
    this.subscriber.on('message', (_channel, payload) => {
      try {
        const event = JSON.parse(payload)
        if (event?.entity === 'api_access_config' && event?.action === 'reload') {
          void this.getConfig(true).catch((error) => this.logFailure('配置广播刷新失败', error))
        }
      } catch (error) { this.logFailure('配置广播解析失败', error) }
    })
    this.flushTimer = setInterval(() => { void this.flush().catch((error) => this.logFailure('日志刷新失败', error)) }, 1000)
    this.configTimer = setInterval(() => { void this.getConfig().catch((error) => this.logFailure('配置刷新失败', error)) }, 10000)
  }

  middleware() {
    return (request: Request, response: Response, next: NextFunction): void => {
      const start = performance.now()
      const originalUrl = request.originalUrl || request.url
      let finished = false
      const record = (): void => {
        try {
          if (finished) return
          finished = true
          if (this.closed || !access.getApiAccessConfig().enabled) return
          const path = access.apiAccessPath(originalUrl)
          if (!this.isApiPath(originalUrl)) return
          const route = typeof request.route?.path === 'string' ? access.apiAccessMatchedRoute(access.apiAccessPath(request.route.path)) : path
          const duration = Math.min(4294967295, Math.max(0, Math.floor(performance.now() - start)))
          const contentType = response.getHeader('content-type')
          const stream = typeof contentType === 'string' && contentType.startsWith('text/event-stream') || response.statusCode === 101
          const { slow, exemption } = access.classifyApiAccess(request.method, path, route, duration, stream)
          const row: ApiAccessRow = {
            request_params: this.requestParams(request), user_id: Number((request as Request & { user?: { userId: number } }).user?.userId ?? 0),
            event_time: new Date().toISOString(), event_id: randomUUID(), runtime: 'nestjs', worker_id: WORKER_ID,
            method: access.apiAccessText(request.method, 16), path, route, query: access.apiAccessText(new URLSearchParams(scrubSensitiveData(request.query) as Record<string, string>).toString(), 2048),
            status_code: response.statusCode, duration_ms: duration, threshold_ms: access.getApiAccessConfig().thresholdMs,
            is_slow: slow ? 1 : 0, exemption, aborted: response.writableFinished ? 0 : 1,
            client_ip: access.apiAccessText(getReqIP(request) ?? '', 128), user_agent: access.apiAccessText(request.get('user-agent') ?? '', 512),
            trace_id: access.apiAccessText(String(response.locals?._traceId ?? response.getHeader('X-Request-Id') ?? ''), 128),
            client_request_id: access.apiAccessText(request.get('x-client-request-id') ?? '', 128),
          }
          if (this.buffer.length >= MAX_BUFFER) {
            this.buffer.splice(0, BATCH_SIZE)
            this.dropped += BATCH_SIZE
            if (Date.now() - this.overflowLogAt >= 60000) {
              this.overflowLogAt = Date.now()
              this.logger.warn(`API 访问日志队列已满 max=${MAX_BUFFER},累计丢弃 ${this.dropped} 条`)
            }
          }
          this.buffer.push(row)
          if (this.buffer.length >= BATCH_SIZE) void this.flush().catch((error) => this.logFailure('日志刷新失败', error))
        } catch (error) { this.logFailure('采集访问日志失败', error) }
      }
      response.once('finish', record)
      response.once('close', record)
      next()
    }
  }

  getConfig(force = false): Promise<access.ApiAccessConfig> {
    if (this.refreshing) return force ? this.refreshing.then(() => this.getConfig()) : this.refreshing
    const version = this.configVersion
    this.refreshing = this.db.getRepository(ApiAccessConfigEntity).findOneBy({ id: 1 }).then((row) => {
      const config = row ? JSON.parse(row.value) : { ...access.defaultApiAccessConfig(), enabled: env.apiAccessLogEnable }
      if (version !== this.configVersion) return access.getApiAccessConfig()
      return access.applyApiAccessConfig(config, env.apiGlobalPrefix)
    }).finally(() => { this.refreshing = null })
    return this.refreshing
  }

  async saveConfig(input: dtos.MonApiAccessConfigDto): Promise<access.ApiAccessConfig> {
    let config: access.ApiAccessConfig
    try { config = access.validateApiAccessConfig(input) }
    catch (error) { throw new BadRequestException(error instanceof Error ? error.message : String(error)) }
    const serialized = JSON.stringify(config)
    if (Buffer.byteLength(serialized) > 65535) throw new BadRequestException('豁免规则内容过长,请减少规则')
    const now = new Date()
    await this.db.getRepository(ApiAccessConfigEntity).upsert({ id: 1, value: serialized, createTime: now, updateTime: now }, ['id'])
    this.configVersion++
    access.applyApiAccessConfig(config, env.apiGlobalPrefix)
    await this.redis.publish(ApiAccessKeys.configUpdatedChannel, JSON.stringify({ entity: 'api_access_config', action: 'reload' }))
    return config
  }

  async list(input: dtos.MonApiAccessQueryDto) {
    const end = input.endTime ? new Date(input.endTime) : new Date()
    const now = Date.now()
    if (!Number.isFinite(end.getTime()) || end.getTime() > now + 60000 || end.getTime() < now - RETENTION_HOURS * 3600000) {
      throw new BadRequestException('查询截止时间无效')
    }
    const format = (time: Date) => time.toISOString().replace('T', ' ').replace('Z', '')
    const conditions = ['event_time >= {start:DateTime64(3)}', 'event_time <= {end:DateTime64(3)}']
    const params: Record<string, string | number> = { start: format(new Date(end.getTime() - input.hours * 3600000)), end: format(end) }
    if (input.path) {
      conditions.push('(positionCaseInsensitive(path,{path:String}) > 0 OR positionCaseInsensitive(route,{path:String}) > 0)')
      params.path = input.path
    }
    if (input.method) { conditions.push('method = {method:String}'); params.method = input.method }
    if (input.runtime) { conditions.push('runtime = {runtime:String}'); params.runtime = input.runtime }
    if (input.statusCode != null) { conditions.push('status_code = {status:UInt16}'); params.status = input.statusCode }
    if (input.minDuration) { conditions.push('duration_ms >= {minimum:UInt32}'); params.minimum = input.minDuration }
    if (input.state === 'slow') conditions.push('is_slow = 1')
    else if (input.state === 'normal') conditions.push("is_slow = 0 AND exemption = ''")
    else if (input.state === 'exempt') conditions.push("exemption != ''")
    const [counts] = await this.ch.query<{ total: string; slow: string; exempt: string; maxDuration: number }>(
      `SELECT count() AS total,countIf(is_slow=1) AS slow,countIf(exemption!='') AS exempt,max(duration_ms) AS maxDuration FROM ${TABLE} WHERE ${conditions.join(' AND ')}`, params,
    )
    if (input.cursor) {
      let cursor: AccessCursor
      try {
        if (!/^[A-Za-z0-9_-]+$/.test(input.cursor)) throw new Error('invalid cursor')
        cursor = JSON.parse(Buffer.from(input.cursor, 'base64url').toString())
        if (cursor.sort !== input.sort || !Number.isSafeInteger(cursor.timestamp) || cursor.timestamp <= 0 || cursor.timestamp > end.getTime() ||
          !Number.isInteger(cursor.duration) || cursor.duration < 0 || cursor.duration > 4294967295 ||
          typeof cursor.eventId !== 'string' || !/^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i.test(cursor.eventId)) throw new Error('invalid cursor')
      } catch { throw new BadRequestException('分页游标无效') }
      params.cursorTime = format(new Date(cursor.timestamp))
      params.cursorId = cursor.eventId
      if (input.sort === 'duration') {
        conditions.push('(duration_ms,event_time,event_id) < ({cursorDuration:UInt32},{cursorTime:DateTime64(3)},{cursorId:String})')
        params.cursorDuration = cursor.duration
      } else conditions.push('(event_time,event_id) < ({cursorTime:DateTime64(3)},{cursorId:String})')
    }
    params.limit = input.pageSize + 1
    const order = `${input.sort === 'duration' ? 'duration_ms DESC,' : ''}event_time DESC,event_id DESC`
    const result = await this.ch.query<Omit<ApiAccessRow, 'event_time'> & { timestamp: string }>(
      `SELECT toUnixTimestamp64Milli(event_time) AS timestamp,event_id,runtime,worker_id,method,path,route,query,request_params,user_id,status_code,duration_ms,threshold_ms,is_slow,exemption,aborted,client_ip,user_agent,trace_id,client_request_id FROM ${TABLE} WHERE ${conditions.join(' AND ')} ORDER BY ${order} LIMIT {limit:UInt32}`, params,
    )
    const hasNext = result.length > input.pageSize
    const rows = result.slice(0, input.pageSize).map((row) => ({ ...row, timestamp: Number(row.timestamp) }))
    const last = rows.at(-1)
    const nextCursor = hasNext && last ? Buffer.from(JSON.stringify({ timestamp: last.timestamp, eventId: last.event_id, duration: last.duration_ms, sort: input.sort })).toString('base64url') : ''
    return { rows, total: Number(counts?.total ?? 0), nextCursor, endTime: end.toISOString(), summary: { slow: Number(counts?.slow ?? 0), exempt: Number(counts?.exempt ?? 0), maxDuration: Number(counts?.maxDuration ?? 0) } }
  }

  async deleteLogs(records: dtos.MonApiAccessSelectedEventDto[]): Promise<void> {
    const timestamps = records.map((record) => record.timestamp)
    const params: Record<string, string> = { start: new Date(Math.min(...timestamps)).toISOString(), end: new Date(Math.max(...timestamps)).toISOString() }
    const tuples = records.map((record, index) => {
      params[`time${index}`] = new Date(record.timestamp).toISOString()
      params[`id${index}`] = record.eventId.toLowerCase()
      return `(parseDateTime64BestEffort({time${index}:String}),{id${index}:String})`
    })
    await this.mutateLogs(`DELETE FROM ${TABLE} WHERE event_time >= parseDateTime64BestEffort({start:String}) AND event_time <= parseDateTime64BestEffort({end:String}) AND (event_time,event_id) IN (${tuples.join(',')}) SETTINGS lightweight_deletes_sync = 1`, params)
  }

  async clearLogs(): Promise<void> {
    await this.mutateLogs(`TRUNCATE TABLE ${TABLE} SETTINGS max_table_size_to_drop = 0`)
  }

  private async mutateLogs(sql: string, params?: Record<string, unknown>): Promise<void> {
    try {
      await this.ch.command(sql, { params, signal: AbortSignal.timeout(30000) })
    } catch (error) {
      this.logFailure('日志清理失败', error)
      throw new ServiceUnavailableException('日志清理结果未确认,请刷新核对')
    }
  }

  private flush(timeoutMs = 5000): Promise<void> {
    if (this.flushing) return this.flushing
    if (!this.buffer.length || Date.now() < this.retryAt) return Promise.resolve()
    const batch = this.buffer.splice(0, BATCH_SIZE)
    this.flushing = this.ch.insert(TABLE, batch, timeoutMs).catch((error) => {
      this.retryAt = Date.now() + 5000
      this.logFailure(`批量写入失败 rows=${batch.length},本批不重放`, error)
    }).finally(() => {
      this.flushing = null
      if (!this.closed && this.buffer.length >= BATCH_SIZE && Date.now() >= this.retryAt) {
        setImmediate(() => { void this.flush().catch((error) => this.logFailure('日志刷新失败', error)) })
      }
    })
    return this.flushing
  }

  async onModuleDestroy(): Promise<void> {
    this.closed = true
    clearInterval(this.flushTimer)
    clearInterval(this.configTimer)
    this.subscriber?.disconnect()
    const deadline = Date.now() + 5000
    if (this.flushing) await this.flushing
    while (this.buffer.length && Date.now() < deadline && Date.now() >= this.retryAt) await this.flush(Math.max(1, deadline - Date.now()))
    if (this.buffer.length) this.logger.warn(`API 访问日志关停预算耗尽,未写入 ${this.buffer.length} 条`)
  }

  private isApiPath(url: string): boolean {
    const prefix = '/' + env.apiGlobalPrefix.replace(/^\/+|\/+$/g, '')
    const path = url.split('?', 1)[0]
    // /api-nest 是本端专用直连口(进程内归一到 globalPrefix)，同样记访问日志
    return prefix === '/' || [prefix, '/api-nest'].some((candidate) => path === candidate || path.startsWith(candidate + '/'))
  }

  private requestParams(request: Request): string {
    // 保留脱敏参数与正文,以 UTF-8 字节限制单条日志大小.
    return access.apiAccessText(JSON.stringify({ params: scrubSensitiveData(request.params), query: scrubSensitiveData(request.query), body: scrubSensitiveData(request.body) }), 60000)
  }

  private logFailure(message: string, error: unknown): void {
    this.logger.error(message, error instanceof Error ? error.stack : String(error))
  }
}
