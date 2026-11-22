import { Injectable } from '@nestjs/common'

import { ClickHouseService } from 'src/shared/clickhouse.service'
import * as tenantContext from 'src/common/tenant_context'
import { ProxyRequestLogEntry, ProxySwitchLogEntry } from './proxy_pool_core'

@Injectable()
export class ProxyStatsChService {
  constructor(private clickhouse: ClickHouseService) {}

  private readonly tenantFilter = '({tenantEnable:UInt8} = 0 OR tenant_id = {tenantId:UInt32})'

  private query<T>(sql: string, params: Record<string, any> = {}): Promise<T[]> {
    return this.clickhouse.query<T>(sql, { ...params, tenantEnable: tenantContext.isEnabled() ? 1 : 0, tenantId: tenantContext.isEnabled() ? tenantContext.getRequiredTenantId() : 0 })
  }

  // ========== 写入 ==========

  async insertRequestLogs(entries: ProxyRequestLogEntry[]): Promise<void> {
    const rows = entries.map(e => ({
      event_time: new Date(e.t).toISOString().replace('T', ' ').slice(0, 19),
      tenant_id: e.tid,
      proxy_id: e.pid,
      context_key: e.ctx,
      success: e.ok,
      latency_ms: e.ms,
      error_type: e.ok ? 'ok' : e.et,
    }))
    await this.clickhouse.insertAsync('biz_proxy_request_log', rows)
  }

  // 同步写入（shutdown drain 用，等 ClickHouse 确认落盘）
  async insertRequestLogsSync(entries: ProxyRequestLogEntry[]): Promise<void> {
    const rows = entries.map(e => ({
      event_time: new Date(e.t).toISOString().replace('T', ' ').slice(0, 19),
      tenant_id: e.tid,
      proxy_id: e.pid,
      context_key: e.ctx,
      success: e.ok,
      latency_ms: e.ms,
      error_type: e.ok ? 'ok' : e.et,
    }))
    await this.clickhouse.insert('biz_proxy_request_log', rows)
  }

  async insertSwitchLogs(entries: ProxySwitchLogEntry[]): Promise<void> {
    const rows = entries.map(e => ({
      event_time: e.eventTime,
      tenant_id: e.tenantId,
      proxy_id_from: e.proxyIdFrom,
      proxy_id_to: e.proxyIdTo,
      context_key: e.contextKey,
      switch_source: e.switchSource,
      channel_id: e.channelId,
      channel_key_id: e.channelKeyId,
      reason: e.reason,
      detail: e.detail,
    }))
    await this.clickhouse.insertAsync('biz_proxy_switch_log', rows)
  }

  async insertSwitchLogsSync(entries: ProxySwitchLogEntry[]): Promise<void> {
    const rows = entries.map(e => ({
      event_time: e.eventTime,
      tenant_id: e.tenantId,
      proxy_id_from: e.proxyIdFrom,
      proxy_id_to: e.proxyIdTo,
      context_key: e.contextKey,
      switch_source: e.switchSource,
      channel_id: e.channelId,
      channel_key_id: e.channelKeyId,
      reason: e.reason,
      detail: e.detail,
    }))
    await this.clickhouse.insert('biz_proxy_switch_log', rows)
  }

  // ========== 查询 ==========

  private resolveTimeRange(timeRange: string): string {
    const map: Record<string, string> = { '1h': '1 HOUR', '6h': '6 HOUR', '24h': '24 HOUR', '7d': '7 DAY', '30d': '30 DAY' }
    return map[timeRange] || '1 HOUR'
  }

  // 1h/6h → 分钟, 24h → 5分钟, 7d/30d → 小时
  private resolveTimeBucket(timeRange: string): string {
    if (timeRange === '7d' || timeRange === '30d') return 'toStartOfHour(event_time)'
    if (timeRange === '24h') return 'toStartOfFiveMinutes(event_time)'
    return 'toStartOfMinute(event_time)'
  }

  async queryDashboard(timeRange: string) {
    const interval = this.resolveTimeRange(timeRange)
    const [errorStats, latencyTrend, trafficDist, summary] = await Promise.all([
      this.queryErrorStats(interval),
      this.queryLatencyTrendGlobal(interval, timeRange),
      this.queryTrafficDist(interval),
      this.querySummary(interval),
    ])
    return { errorStats, latencyTrend, trafficDist, summary }
  }

  private async queryErrorStats(interval: string) {
    const byProxy = await this.query<{ proxy_id: string; error_type: string; cnt: string }>(
      `SELECT proxy_id, error_type, count() AS cnt FROM biz_proxy_request_log WHERE ${this.tenantFilter} AND event_time >= now() - INTERVAL ${interval} AND success = 0 GROUP BY proxy_id, error_type ORDER BY proxy_id`,
    )
    const byContext = await this.query<{ context_key: string; error_type: string; cnt: string }>(
      `SELECT context_key, error_type, count() AS cnt FROM biz_proxy_request_log WHERE ${this.tenantFilter} AND event_time >= now() - INTERVAL ${interval} AND success = 0 GROUP BY context_key, error_type ORDER BY context_key`,
    )
    return { byProxy, byContext }
  }

  private async queryLatencyTrendGlobal(interval: string, timeRange: string) {
    const bucket = this.resolveTimeBucket(timeRange)
    return this.query<{ minute: string; avg_latency: string; p95: string; p99: string; requests: string; errors: string }>(
      `SELECT ${bucket} AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE ${this.tenantFilter} AND event_time >= now() - INTERVAL ${interval} GROUP BY minute ORDER BY minute`,
    )
  }

  async queryLatencyTrend(proxyId: number, timeRange: string, contextKey?: string) {
    const interval = this.resolveTimeRange(timeRange)
    const bucket = this.resolveTimeBucket(timeRange)
    const ctxFilter = contextKey ? 'AND context_key = {contextKey:String}' : ''
    const params: Record<string, any> = { proxyId }
    if (contextKey) params.contextKey = contextKey
    return this.query<{ minute: string; avg_latency: string; p95: string; p99: string; requests: string; errors: string }>(
      `SELECT ${bucket} AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE ${this.tenantFilter} AND proxy_id = {proxyId:UInt32} AND event_time >= now() - INTERVAL ${interval} ${ctxFilter} GROUP BY minute ORDER BY minute`,
      params,
    )
  }

  private async queryTrafficDist(interval: string) {
    return this.query<{ proxy_id: string; requests: string }>(
      `SELECT proxy_id, count() AS requests FROM biz_proxy_request_log WHERE ${this.tenantFilter} AND event_time >= now() - INTERVAL ${interval} GROUP BY proxy_id ORDER BY requests DESC`,
    )
  }

  private async querySummary(interval: string) {
    const rows = await this.query<{ total: string; success: string; avg_latency: string }>(
      `SELECT count() AS total, countIf(success = 1) AS success, avg(latency_ms) AS avg_latency FROM biz_proxy_request_log WHERE ${this.tenantFilter} AND event_time >= now() - INTERVAL ${interval}`,
    )
    return rows[0] || { total: '0', success: '0', avg_latency: '0' }
  }

  async queryContextHistory(proxyId: number, timeRange: string) {
    const interval = this.resolveTimeRange(timeRange)
    return this.query<{ context_key: string; requests: string; success_rate: string; avg_latency: string; errors: string }>(
      `SELECT context_key, count() AS requests, countIf(success = 1) / count() AS success_rate, avg(latency_ms) AS avg_latency, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE ${this.tenantFilter} AND proxy_id = {proxyId:UInt32} AND event_time >= now() - INTERVAL ${interval} GROUP BY context_key`,
      { proxyId },
    )
  }

  async querySwitchLogs(params: { proxyId?: number; switchSource?: string; contextKey?: string; limit: number; offset: number }) {
    const conditions = [this.tenantFilter]
    const queryParams: Record<string, any> = { limit: params.limit, offset: params.offset }
    if (params.proxyId) { conditions.push('(proxy_id_from = {proxyId:UInt32} OR proxy_id_to = {proxyId:UInt32})'); queryParams.proxyId = params.proxyId }
    if (params.switchSource) { conditions.push('switch_source = {switchSource:String}'); queryParams.switchSource = params.switchSource }
    if (params.contextKey) { conditions.push('context_key = {contextKey:String}'); queryParams.contextKey = params.contextKey }
    const where = conditions.join(' AND ')
    const [rows, countRows] = await Promise.all([
      this.query<{ event_time: string; proxy_id_from: string; proxy_id_to: string; context_key: string; switch_source: string; channel_id: string; channel_key_id: string; reason: string; detail: string }>(
        `SELECT event_time, proxy_id_from, proxy_id_to, context_key, switch_source, channel_id, channel_key_id, reason, detail FROM biz_proxy_switch_log WHERE ${where} ORDER BY event_time DESC LIMIT {limit:UInt32} OFFSET {offset:UInt32}`,
        queryParams,
      ),
      this.query<{ cnt: string }>(`SELECT count() AS cnt FROM biz_proxy_switch_log WHERE ${where}`, queryParams),
    ])
    return { rows, total: Number(countRows[0]?.cnt || 0) }
  }
}
