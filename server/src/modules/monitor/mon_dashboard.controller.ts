import { Controller, Get, Logger, Req, Res } from '@nestjs/common'
import type { OnModuleDestroy } from '@nestjs/common'
import { ApiTags, ApiOperation } from '@nestjs/swagger'
import { JwtService } from '@nestjs/jwt'
import { InjectRedis } from '@nestjs-modules/ioredis'
import Redis from 'ioredis'
import type { Request, Response } from 'express'
import { once } from 'node:events'
import { exhaustMap, map, shareReplay, timer } from 'rxjs'

import { RequiresPermissions } from 'src/common/decorators'
import { env } from 'src/common/env'
import { AuthService } from 'src/modules/system/sys_auth.service'
import { TenantService } from 'src/modules/system/sys_tenant.service'
import { AdminKeys } from 'src/modules/sys_redis_keys'
import type { Payload } from 'src/modules/login/login.interface'
import { ServerService } from './mon_server.service'
import { MonDashboardService } from './mon_dashboard.service'
import { MonProcessMetricsService } from './mon_dashboard_process.service'
import { MonWorkerRegistryService } from './mon_worker_registry.service'
import { MonClickHouseService } from './mon_clickhouse.service'

@ApiTags('仪表盘')
@Controller('monitor/dashboard')
export class MonDashboardController implements OnModuleDestroy {
  private readonly logger = new Logger(MonDashboardController.name)
  private readonly streams = new Set<AbortController>()
  private readonly snapshots = timer(0, 5000).pipe(
    exhaustMap(() => this.getAll()),
    map(data => ({ data, sections: Object.fromEntries(Object.entries(data).map(([key, value]) => [key, JSON.stringify(value)])) })),
    shareReplay({ bufferSize: 1, refCount: true }),
  )

  onModuleDestroy() { for (const stream of this.streams) stream.abort() }

  constructor(
    private readonly serverService: ServerService,
    private readonly dashboardService: MonDashboardService,
    private readonly processMetricsService: MonProcessMetricsService,
    private readonly workerRegistry: MonWorkerRegistryService,
    private readonly clickhouseService: MonClickHouseService,
    private readonly jwtService: JwtService,
    private readonly authService: AuthService,
    private readonly tenantService: TenantService,
    @InjectRedis() private readonly redis: Redis,
  ) {}

  @Get('stream')
  @RequiresPermissions('monitor:dashboard:query')
  async stream(@Req() request: Request, @Res() response: Response) {
    return this.streamResponse(request, response, false)
  }

  @Get('worker-stream')
  @RequiresPermissions('monitor:resource:list')
  async workerStream(@Req() request: Request, @Res() response: Response) {
    return this.streamResponse(request, response, true)
  }

  private async streamResponse(request: Request, response: Response, workerOnly: boolean) {
    const controller = new AbortController()
    const close = () => controller.abort()
    const token = request.headers.authorization.slice(7)
    const payload = this.jwtService.verify<Payload & { exp?: number }>(token)
    this.streams.add(controller)
    response.once('close', close)
    request.once('aborted', close)
    const expiry = payload.exp === undefined ? undefined : setTimeout(close, Math.min(2_147_483_647, Math.max(0, payload.exp * 1000 - Date.now())))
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
          this.jwtService.verify(token)
          await this.authService.validateToken(payload.userId, payload.pv, token, payload.tenantId)
          if (env.tenantEnable) await this.tenantService.validTenant(payload.tenantId)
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

  // 仪表盘全量数据（单接口聚合）。返回 MySQL/Redis 状态、主机/IP、磁盘、进程 cwd/argv 等运维内部信息，属敏感运行面，
  // 必须挂 monitor:dashboard:query（对齐 Go/Rust/py/java/kotlin）。前端首页按同权限优雅降级：有权限才拉取展示，
  // 无权限显示欢迎态、不调用本接口（见 server_admin_ui/src/views/dashboard.vue），既不泄露也不 403。
  // 监控端点：逐子系统容错降级，单个子系统异常不拖垮整个面板，并打日志暴露具体失败项
  @Get()
  @RequiresPermissions('monitor:dashboard:query')
  @ApiOperation({ summary: '仪表盘全量数据' })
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
