import { Injectable, Logger } from '@nestjs/common'
import type { OnModuleDestroy } from '@nestjs/common'
import { InjectRedis } from '@nestjs-modules/ioredis'
import Redis from 'ioredis'
import type { Request, Response } from 'express'
import { once } from 'node:events'
import { exhaustMap, map, shareReplay, timer } from 'rxjs'

import { AuthService } from 'src/modules/system/sys_auth.service'
import { AdminKeys } from 'src/modules/sys_redis_keys'
import { ServerService } from './mon_server.service'
import { MonDashboardService } from './mon_dashboard.service'
import { MonProcessMetricsService } from './mon_dashboard_process.service'
import { MonWorkerRegistryService } from './mon_worker_registry.service'
import { MonClickHouseService } from './mon_clickhouse.service'

@Injectable()
export class MonDashboardStreamService implements OnModuleDestroy {
  private readonly logger = new Logger(MonDashboardStreamService.name)
  private readonly streams = new Set<AbortController>()
  private readonly snapshots = timer(0, 5000).pipe(
    exhaustMap(() => this.getAll()),
    map(data => ({ data, sections: Object.fromEntries(Object.entries(data).map(([key, value]) => [key, JSON.stringify(value)])) })),
    shareReplay({ bufferSize: 1, refCount: true }),
  )

  onModuleDestroy() {
    for (const stream of this.streams) stream.abort()
  }

  constructor(
    private readonly serverService: ServerService,
    private readonly dashboardService: MonDashboardService,
    private readonly processMetricsService: MonProcessMetricsService,
    private readonly workerRegistry: MonWorkerRegistryService,
    private readonly clickhouseService: MonClickHouseService,
    private readonly authService: AuthService,
    @InjectRedis() private readonly redis: Redis,
  ) {}

  async streamResponse(request: Request, response: Response, workerOnly: boolean) {
    const controller = new AbortController()
    const close = () => controller.abort()
    const token = request.headers.authorization.slice(7)
    const payload = this.authService.verifyToken(token)
    this.streams.add(controller)
    response.once('close', close)
    request.once('aborted', close)
    const remaining = payload.exp * 1000 - Date.now()
    // 超长会话仍在每次推送和 15 秒心跳时验签，避免长定时器提前截断连接。
    const expiry = remaining <= 2_147_483_647 ? setTimeout(close, Math.max(0, remaining)) : undefined
    response.setHeader('Content-Type', 'text/event-stream')
    response.setHeader('Cache-Control', 'no-cache, no-transform')
    response.setHeader('X-Accel-Buffering', 'no')
    response.flushHeaders()
    let previous: Record<string, string> | undefined
    let pending: { data: Record<string, unknown>; sections: Record<string, string> } | undefined
    let heartbeatDue = false, writing = false
    let flushWork = Promise.resolve()
    const flush = () => {
      if (writing || controller.signal.aborted) return
      writing = true
      flushWork = (async () => {
        while (!controller.signal.aborted && (pending || heartbeatDue)) {
          let frame: string
          if (pending) {
            const snapshot = pending
            pending = undefined
            const patch = Object.fromEntries(Object.entries(snapshot.data).filter(([key]) => previous?.[key] !== snapshot.sections[key]))
            if (!Object.keys(patch).length) continue
            frame = `event: ${previous ? 'patch' : 'snapshot'}\ndata: ${JSON.stringify(patch)}\n\n`
            previous = snapshot.sections
          } else {
            heartbeatDue = false
            frame = ': heartbeat\n\n'
          }
          await this.authService.verifyAndValidateSession(token)
          const permissions: string[] = JSON.parse(await this.redis.get(AdminKeys.permissions(payload.userId)) ?? '[]')
          if (!permissions.includes('*:*:*') && !permissions.includes(workerOnly ? 'monitor:resource:list' : 'monitor:dashboard:query')) { close(); break }
          if (controller.signal.aborted) break
          if (!response.write(frame)) await once(response, 'drain', { signal: AbortSignal.any([controller.signal, AbortSignal.timeout(30_000)]) })
        }
      })().catch(error => {
        if (!controller.signal.aborted) this.logger.error('推送仪表盘数据失败', error)
        close()
      }).finally(() => {
        writing = false
        if (pending || heartbeatDue) flush()
      })
    }
    const subscription = this.snapshots.subscribe({
      next: snapshot => { pending = workerOnly ? { data: { cluster: snapshot.data.cluster }, sections: { cluster: snapshot.sections.cluster } } : snapshot; flush() },
      error: error => { this.logger.error('采集仪表盘数据失败', error); close() },
    })
    const heartbeat = setInterval(() => { heartbeatDue = true; flush() }, 15_000)
    try {
      if (!controller.signal.aborted) await new Promise<void>(resolve => controller.signal.addEventListener('abort', () => resolve(), { once: true }))
    } finally {
      close()
      subscription.unsubscribe()
      this.streams.delete(controller)
      clearInterval(heartbeat)
      clearTimeout(expiry)
      response.removeListener('close', close)
      request.removeListener('aborted', close)
      await flushWork
      if (!response.writableEnded) response.end()
    }
  }

  // 监控端点：逐子系统容错降级，单个子系统异常不拖垮整个面板，并打日志暴露具体失败项
  async getAll() {
    const safe = async (fn: () => any, fallback: any, label: string) => {
      try {
        return await fn()
      } catch (e) {
        this.logger.warn(`[dashboard] ${label} 采集失败: ${e instanceof Error ? (e.stack || e.message) : String(e)}`)
        return fallback
      }
    }
    const [cpu, mem, sys, sysFiles, node, mysqlStatus, redisInfo, clickhouseOverview, processMetrics, clusterMetrics] = await Promise.all([
      safe(() => this.serverService.getCpu(), {}, 'cpu'),
      safe(() => this.serverService.getMem(), {}, 'mem'),
      safe(() => this.serverService.getSys(), {}, 'sys'),
      safe(() => this.serverService.getSysFiles(), [], 'sysFiles'),
      safe(() => this.serverService.getNode(), {}, 'node'),
      safe(() => this.dashboardService.getMysqlStatus(), {}, 'mysql'),
      safe(() => this.dashboardService.getRedisInfo(), { info: {}, commandStats: [], dbSize: 0 }, 'redis'),
      safe(() => this.clickhouseService.getOverview(), { connected: false, version: '', database: '', uptime: '', tableCount: 0, totalRows: 0, totalBytes: 0, topTables: [] }, 'clickhouse'),
      safe(() => this.processMetricsService.getMetrics(), {}, 'process'),
      safe(() => this.workerRegistry.getAllWorkerMetrics(), { workers: [], metrics: {}, slots: {} }, 'cluster'),
    ])
    return {
      server: { cpu, mem, sys, sysFiles, node },
      mysql: mysqlStatus,
      redis: redisInfo,
      clickhouse: clickhouseOverview,
      process: processMetrics,
      cluster: clusterMetrics,
    }
  }
}
