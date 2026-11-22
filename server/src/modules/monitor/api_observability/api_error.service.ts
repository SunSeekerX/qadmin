import { BadRequestException, HttpException, Injectable, Logger, OnModuleDestroy, ServiceUnavailableException } from '@nestjs/common'
import { InjectRedis } from '@nestjs-modules/ioredis'
import Redis from 'ioredis'
import { randomUUID } from 'node:crypto'
import type { Request } from 'express'

import * as observation from 'src/common/observability'
import { env } from 'src/common/env'
import * as keys from 'src/modules/sys_redis_keys'
import { ClickHouseService } from 'src/shared/clickhouse.service'
import { ApiErrorRecord, setApiErrorSink } from 'src/common/api_log_context'
import { setApiErrorFilterSink } from 'src/common/filter'
import type { FrontendErrorEventDto, ObservabilitySelectedEventDto } from './api_log.dto'

const TABLE = 'mon_error_log'
const FLUSH_INTERVAL_MS = 500
const FLUSH_BATCH_SIZE = 200
const MAX_BUFFER = 5000
const MAX_QUERY_HOURS = 24 * 90

const cap = observation.capObservabilityText

const safeJson = (value: unknown, length: number): string => {
  if (value == null) return ''
  try {
    return cap(JSON.stringify(value), length)
  } catch {
    return cap(value, length)
  }
}

const normalizePath = observation.observabilityPath

export interface ObservabilityErrorRow {
  event_time: string
  occurred_at: string
  event_id: string
  category: observation.ObservabilityCategory
  business_code: number
  source: 'frontend' | 'backend'
  app: string
  runtime: string
  error_type: string
  fingerprint: string
  message: string
  stack: string
  method: string
  path: string
  route: string
  status_code: number
  duration_ms: number
  trace_id: string
  client_request_id: string
  release: string
  session_id: string
  user_agent: string
  client_ip: string
  metadata: string
}

export interface ObservabilityQuery {
  category?: string
  app?: string
  endTime?: string
  hours?: number
  source?: string
  runtime?: string
  errorType?: string
  path?: string
  statusCode?: number
  cursor?: string
  sort?: string
  limit?: number
}

export interface ObservabilityRow extends ObservabilityErrorRow {
  id?: string
  timestamp?: number
}

@Injectable()
export class ApiErrorService implements OnModuleDestroy {
  private readonly logger = new Logger(ApiErrorService.name)
  private readonly buffer: ObservabilityRow[] = []
  private readonly timer: NodeJS.Timeout
  private flushing: Promise<void> | null = null
  private retryAt = 0
  private overflowLogAt = 0
  private dropped = 0
  private closed = false

  constructor(private readonly ch: ClickHouseService, @InjectRedis() private readonly redis: Redis) {
    setApiErrorSink(this)
    setApiErrorFilterSink(({ request, response, statusCode, businessCode, error }) => {
      const body = error instanceof HttpException ? error.getResponse() as any : null
      const message = body?.message ?? body?.msg ?? (typeof body === 'string' ? body : (error as any)?.message)
      this.recordApiError({
        timestamp: Date.now(),
        method: request?.method || '',
        path: request?.originalUrl || request?.url || '',
        route: request?.route?.path || '',
        statusCode,
        businessCode,
        duration: 0,
        ip: request?.ip,
        userAgent: request?.headers?.['user-agent'],
        traceId: response?.locals?._traceId ?? response?.getHeader('X-Request-Id'),
        clientRequestId: request?.headers?.['x-client-request-id'],
        errorType: statusCode >= 400 ? 'api_error' : 'business_error',
        message: Array.isArray(message) ? message.join('\n') : message || '',
        stack: (error as any)?.stack || '',
      })
    })
    this.timer = setInterval(() => {
      void this.flush().catch((error) => console.error(error))
    }, FLUSH_INTERVAL_MS)
  }

  recordApiError(record: ApiErrorRecord): void {
    this.enqueue({
      event_time: new Date(record.timestamp || Date.now()).toISOString(),
      occurred_at: new Date(record.timestamp || Date.now()).toISOString(),
      event_id: randomUUID(),
      category: 'application',
      business_code: record.businessCode ?? 0,
      source: 'backend',
      app: '',
      runtime: 'nest',
      error_type: record.errorType || 'api_error',
      fingerprint: '',
      message: cap(record.message || `HTTP ${record.statusCode}`, 4000),
      stack: cap(record.stack, 12000),
      method: cap(record.method, 16),
      path: normalizePath(record.path),
      route: cap(record.route, 256),
      status_code: this.statusCode(record.statusCode),
      duration_ms: this.duration(record.duration),
      trace_id: cap(record.traceId, 128),
      client_request_id: cap(record.clientRequestId, 128),
      release: cap(env.appRelease, 128),
      session_id: '',
      user_agent: cap(record.userAgent, 512),
      client_ip: cap(record.ip, 128),
      metadata: '',
    })
  }

  async recordFrontendEvents(events: FrontendErrorEventDto[], request: Request) {
    const pipeline = this.redis.pipeline()
    const commands = new Map<number, number>()
    for (const [index, event] of events.entries()) {
      const hash = observation.observabilityEventHash(event)
      if (hash) {
        commands.set(index, commands.size)
        pipeline.set(keys.ObservabilityKeys.clientEvent(hash), '1', 'EX', keys.ObservabilityRedisKeyTTL.CLIENT_EVENT, 'NX')
      }
    }
    const results = commands.size ? await pipeline.exec() : []
    if (results == null || results.some(([error]) => error)) {
      throw results?.find(([error]) => error)?.[0] ?? new Error('错误事件去重未返回结果')
    }
    const acceptedEventIds: string[] = []
    for (const [index, event] of events.entries()) {
      const command = commands.get(index)
      if (command == null || results[command][1] === 'OK') this.enqueue(this.frontendRow(event, request))
      if (event.eventId) acceptedEventIds.push(event.eventId)
    }
    return { accepted: events.length, acceptedEventIds }
  }

  async query(query: ObservabilityQuery = {}) {
    const hours = this.clampInt(query.hours, 24, 1, MAX_QUERY_HOURS)
    const limit = this.clampInt(query.limit, 100, 1, 1000)
    const end = new Date(query.endTime ?? Date.now())
    if (!Number.isFinite(end.getTime()) || end.getTime() > Date.now() + 60000 || end.getTime() < Date.now() - MAX_QUERY_HOURS * 3600000) throw new BadRequestException('查询截止时间无效')
    const endTime = end.toISOString()
    const startTime = new Date(Date.parse(endTime) - hours * 3600000).toISOString()
    const conditions = ['event_time >= parseDateTime64BestEffort({startTime:String})', 'event_time < parseDateTime64BestEffort({endTime:String})']
    const params: Record<string, string | number> = { hours, limit: limit + 1, startTime, endTime }
    if (query.category) {
      conditions.push(`${observation.OBSERVABILITY_CATEGORY_SQL} = {category:String}`)
      params.category = query.category
    }
    if (query.app) {
      conditions.push('app = {app:String}')
      params.app = query.app
    }
    if (query.source) {
      conditions.push('source = {source:String}')
      params.source = cap(query.source, 32)
    }
    if (query.runtime) {
      conditions.push('runtime = {runtime:String}')
      params.runtime = cap(query.runtime, 32)
    }
    if (query.errorType) {
      conditions.push('error_type = {errorType:String}')
      params.errorType = cap(query.errorType, 64)
    }
    if (query.path) {
      conditions.push('positionCaseInsensitiveUTF8(path, {path:String}) > 0')
      params.path = query.path
    }
    if (query.statusCode != null && Number.isFinite(Number(query.statusCode))) {
      conditions.push('status_code = {statusCode:UInt16}')
      params.statusCode = this.statusCode(query.statusCode)
    }
    const where = conditions.join(' AND ')
    const rowConditions = [...conditions]
    if (query.cursor) {
      try {
        const cursor = JSON.parse(Buffer.from(query.cursor, 'base64url').toString())
        if (!Number.isSafeInteger(cursor.timestamp) || cursor.timestamp <= 0 || cursor.timestamp > end.getTime() || typeof cursor.eventId !== 'string' || !/^[A-Za-z0-9:_-]{1,128}$/.test(cursor.eventId) || cursor.sort !== (query.sort ?? 'time') || !Number.isInteger(cursor.duration) || cursor.duration < 0 || cursor.duration > 4294967295) throw new Error('invalid cursor')
        params.cursorTime = new Date(cursor.timestamp).toISOString()
        params.cursorId = cursor.eventId
        params.cursorDuration = cursor.duration
        rowConditions.push(query.sort === 'duration' ? '(duration_ms,event_time,event_id) < ({cursorDuration:UInt32},parseDateTime64BestEffort({cursorTime:String}),{cursorId:String})' : '(event_time,event_id) < (parseDateTime64BestEffort({cursorTime:String}),{cursorId:String})')
      } catch { throw new BadRequestException('分页游标无效') }
    }
    const rowWhere = rowConditions.join(' AND ')
    const order = query.sort === 'duration' ? 'duration_ms DESC,event_time DESC,event_id DESC' : 'event_time DESC,event_id DESC'
    const [rows, totalRows, summary] = await Promise.all([
      this.ch.query<ObservabilityRow>(
        `SELECT event_time,toUnixTimestamp64Milli(event_time) AS timestamp,occurred_at,event_id,source,app,runtime,error_type,
         ${observation.OBSERVABILITY_CATEGORY_SQL} AS event_category,
         ${observation.OBSERVABILITY_FINGERPRINT_SQL} AS error_fingerprint,
         message,stack,method,path,route,status_code,business_code,duration_ms,trace_id,client_request_id,release,session_id,user_agent,client_ip,metadata
         FROM ${TABLE} WHERE ${rowWhere} ORDER BY ${order} LIMIT {limit:UInt32}`,
        params,
      ),
      this.ch.query<{ total: number | string; frontend: number | string; backend: number | string; fingerprints: number | string }>(
        `SELECT count() AS total,countIf(source='frontend') AS frontend,countIf(source='backend') AS backend,
        uniqExact(${observation.OBSERVABILITY_FINGERPRINT_SQL}) AS fingerprints FROM ${TABLE} WHERE ${where}`, params),
      this.ch.query<{ source: string; runtime: string; error_type: string; status_code: number; count: number | string; last_seen: string }>(
        `SELECT source,runtime,error_type,status_code,count() AS count,max(event_time) AS last_seen
         FROM ${TABLE} WHERE ${where} GROUP BY source,runtime,error_type,status_code ORDER BY count DESC LIMIT 100`,
        params,
      ),
    ])
    const counts = totalRows[0]
    const hasNext = rows.length > limit
    const list = rows.slice(0, limit).map((row) => {
      const data = row as ObservabilityRow & { event_category: observation.ObservabilityCategory; error_fingerprint: string }
      const { event_category, error_fingerprint, ...rest } = data
      return { ...rest, timestamp: Number(rest.timestamp), category: event_category, fingerprint: error_fingerprint }
    })
    const last = list.at(-1)
    const nextCursor = hasNext && last ? Buffer.from(JSON.stringify({ timestamp: last.timestamp, eventId: last.event_id, duration: last.duration_ms, sort: query.sort ?? 'time' })).toString('base64url') : ''
    return { hours, nextCursor, limit, endTime, total: Number(counts?.total ?? 0), rows: list, summary: summary.map((row) => ({ ...row, count: Number(row.count) })),
      counts: { frontend: Number(counts?.frontend ?? 0), backend: Number(counts?.backend ?? 0), fingerprints: Number(counts?.fingerprints ?? 0) } }
  }

  async deleteLogs(records: ObservabilitySelectedEventDto[]): Promise<void> {
    const timestamps = records.map((record) => record.timestamp)
    const params: Record<string, string | number> = { start: new Date(Math.min(...timestamps)).toISOString(), end: new Date(Math.max(...timestamps)).toISOString() }
    const tuples = records.map((record, index) => {
      params[`time${index}`] = new Date(record.timestamp).toISOString()
      params[`id${index}`] = record.eventId
      params[`fingerprint${index}`] = record.fingerprint
      return `(parseDateTime64BestEffort({time${index}:String}),{id${index}:String},{fingerprint${index}:String})`
    })
    await this.mutateLogs(`DELETE FROM ${TABLE} WHERE event_time >= parseDateTime64BestEffort({start:String}) AND event_time <= parseDateTime64BestEffort({end:String}) AND (event_time,event_id,${observation.OBSERVABILITY_FINGERPRINT_SQL}) IN (${tuples.join(',')}) SETTINGS lightweight_deletes_sync = 1`, params)
  }

  async clearLogs(): Promise<void> {
    await this.mutateLogs(`TRUNCATE TABLE ${TABLE} SETTINGS max_table_size_to_drop = 0`)
  }

  private async mutateLogs(sql: string, params?: Record<string, string | number>): Promise<void> {
    try {
      await this.ch.command(sql, { params, signal: AbortSignal.timeout(30000) })
    } catch (error) {
      this.logger.error('错误观测日志清理失败', error instanceof Error ? error.stack : String(error))
      throw new ServiceUnavailableException('日志清理结果未确认,请刷新核对')
    }
  }

  private frontendRow(event: FrontendErrorEventDto, request: Request): ObservabilityRow {
    const message = cap(event.message, 4000)
    const stack = cap(event.stack, 12000)
    const errorType = cap(event.type || 'runtime_error', 64)
    const source = 'frontend' as const
    const app = event.metadata && typeof event.metadata === 'object' ? cap((event.metadata as any).app, 16) : ''
    const status = event.status ?? 0
    const row: ObservabilityRow = {
      event_time: new Date().toISOString(),
      occurred_at: event.occurredAt == null ? new Date().toISOString() : new Date(event.occurredAt).toISOString(),
      event_id: event.eventId || randomUUID(),
      category: 'application',
      business_code: this.statusCode(event.code),
      source,
      app: app === 'admin' || app === 'client' ? app : '',
      runtime: 'browser',
      error_type: errorType,
      fingerprint: '',
      message,
      stack,
      method: cap(event.method, 16),
      path: normalizePath(event.path),
      route: cap(event.route, 256),
      status_code: Number.isFinite(status) && status >= 0 ? this.statusCode(status) : 0,
      duration_ms: this.duration(event.durationMs),
      trace_id: cap(event.traceId, 128),
      client_request_id: cap(event.clientRequestId, 128),
      release: cap(event.release, 128),
      session_id: cap(event.sessionId, 128),
      user_agent: cap(event.userAgent || request.headers['user-agent'], 512),
      client_ip: cap(request.ip, 128),
      metadata: safeJson(event.metadata, 4000),
    }
    return row
  }

  private enqueue(row: ObservabilityRow): void {
    if (this.closed) return
    row.category = observation.observabilityCategory(row.error_type, row.status_code, row.business_code, row.message)
    row.fingerprint = observation.observabilityFingerprint(row.source, row.error_type, row.method, row.path, row.status_code, row.business_code, row.message, row.stack)
    if (this.buffer.length >= MAX_BUFFER) {
      this.buffer.splice(0, 100)
      this.dropped += 100
      if (Date.now() - this.overflowLogAt >= 60000) {
        this.overflowLogAt = Date.now()
        this.logger.warn(`错误日志缓冲超限 max=${MAX_BUFFER},累计丢弃 ${this.dropped} 条`)
      }
    }
    this.buffer.push(row)
  }

  private flush(timeoutMs = 5000): Promise<void> {
    if (this.flushing) return this.flushing
    if (this.buffer.length === 0 || Date.now() < this.retryAt) return Promise.resolve()
    const batch = this.buffer.splice(0, FLUSH_BATCH_SIZE)
    this.flushing = this.ch.insert(TABLE, batch, timeoutMs).catch((error) => {
      // MergeTree 写超时可能已经提交,不重放未知结果.
      this.retryAt = Date.now() + 5000
      this.logger.error(`观测日志写入失败,本批 ${batch.length} 条不重放`, error instanceof Error ? error.stack : String(error))
    }).finally(() => { this.flushing = null })
    return this.flushing
  }

  async onModuleDestroy(): Promise<void> {
    this.closed = true
    clearInterval(this.timer)
    setApiErrorSink(null)
    setApiErrorFilterSink(null)
    const deadline = Date.now() + 5000
    if (this.flushing) await this.flushing
    while (this.buffer.length && Date.now() < deadline && Date.now() >= this.retryAt) {
      await this.flush(Math.max(1, deadline - Date.now()))
    }
    if (this.buffer.length) this.logger.warn(`观测日志关停预算耗尽,未写入 ${this.buffer.length} 条`)
  }

  private clampInt(value: unknown, fallback: number, min: number, max: number): number {
    const n = Number(value)
    return Number.isFinite(n) ? Math.min(max, Math.max(min, Math.trunc(n))) : fallback
  }

  private statusCode(value: unknown): number {
    const n = Number(value)
    return Number.isFinite(n) ? Math.min(65535, Math.max(0, Math.trunc(n))) : 0
  }

  private duration(value: unknown): number {
    const n = Number(value)
    return Number.isFinite(n) ? Math.min(4294967295, Math.max(0, Math.trunc(n))) : 0
  }
}
