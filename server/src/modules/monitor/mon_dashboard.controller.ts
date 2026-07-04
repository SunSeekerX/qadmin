import { Controller, Get, Logger } from '@nestjs/common'
import { ApiTags, ApiOperation } from '@nestjs/swagger'

import { RequiresPermissions } from 'src/common/decorators'
import { ServerService } from './mon_server.service'
import { MonDashboardService } from './mon_dashboard.service'
import { MonProcessMetricsService } from './mon_dashboard_process.service'
import { MonWorkerRegistryService } from './mon_worker_registry.service'
import { MonClickHouseService } from './mon_clickhouse.service'

@ApiTags('仪表盘')
@Controller('monitor/dashboard')
export class MonDashboardController {
  private readonly logger = new Logger(MonDashboardController.name)

  constructor(
    private readonly serverService: ServerService,
    private readonly dashboardService: MonDashboardService,
    private readonly processMetricsService: MonProcessMetricsService,
    private readonly workerRegistry: MonWorkerRegistryService,
    private readonly clickhouseService: MonClickHouseService,
  ) {}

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
