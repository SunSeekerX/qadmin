import { Module } from '@nestjs/common'
import { TypeOrmModule } from '@nestjs/typeorm'

import { AUDIT_LOG_SINK } from 'src/common/audit_log_sink'
import { SystemModule } from 'src/modules/system/system.module'
import { LogService } from './mon_log.service'
import { OnlineService } from './mon_online.service'
import { JobService } from './mon_job.service'
import { CacheService } from './mon_cache.service'
import { ServerService } from './mon_server.service'
import { MonDashboardService } from './mon_dashboard.service'
import { MonDashboardStreamService } from './mon_dashboard_stream.service'
import { MonProcessMetricsService } from './mon_dashboard_process.service'
import { MonDatabaseService } from './mon_database.service'
import { MonDiagnosticsService } from './mon_diagnostics.service'
import { MonResourceMonitorService } from './mon_resource_monitor.service'
import { MonWorkerRegistryService } from './mon_worker_registry.service'
import { MonClickHouseController } from './mon_clickhouse.controller'
import { MonClickHouseService } from './mon_clickhouse.service'
import { PerfTracerService } from './perf_tracer.service'
import { MonTrendSamplerService } from './mon_trend_sampler.service'
import { MonCronTrackerService } from './mon_cron_tracker.service'
import { MonDiagProfileBusService } from './mon_diag_profile_bus.service'
import { MonServerController } from './mon_server.controller'
import { MonWorkerController } from './mon_worker.controller'
import { LogController } from './mon_log.controller'
import { OnlineController } from './mon_online.controller'
import { JobController } from './mon_job.controller'
import { CacheController } from './mon_cache.controller'
import { MonDashboardController } from './mon_dashboard.controller'
import { MonDatabaseController } from './mon_database.controller'
import { MonDiagController } from './mon_diag.controller'
import { MonDiagnosticsController } from './mon_diagnostics.controller'
import { MonResourceController } from './mon_resource.controller'

import { MonFrontendAlert, MonFrontendConfig, MonJob, MonJobLog, MonLogininfor, MonOperLog, MonTableSizeSnapshot } from './monitor.entities'
import { FrontendObservabilityService } from './frontend_observability.service'
import { FrontendObservabilityController } from './frontend_observability.controller'
import { MonGoMemoryController } from './mon_go_memory.controller'
import { MonGoMemoryService } from './mon_go_memory.service'

@Module({
  imports: [
    TypeOrmModule.forFeature([MonJob, MonJobLog, MonLogininfor, MonOperLog, MonTableSizeSnapshot, MonFrontendConfig, MonFrontendAlert]),
    SystemModule,
  ],
  controllers: [
    MonGoMemoryController,
    FrontendObservabilityController,
    LogController, OnlineController, JobController, CacheController,
    MonDashboardController, MonDatabaseController, MonDiagController,
    MonDiagnosticsController, MonResourceController, MonClickHouseController,
    MonServerController, MonWorkerController,
  ],
  providers: [
    MonGoMemoryService,
    FrontendObservabilityService,
    LogService, OnlineService, JobService, CacheService, ServerService,
    MonDashboardService, MonDashboardStreamService, MonProcessMetricsService, MonDatabaseService,
    MonDiagnosticsService, MonResourceMonitorService, MonWorkerRegistryService,
    MonClickHouseService, PerfTracerService, MonTrendSamplerService,
    MonCronTrackerService, MonDiagProfileBusService,
    { provide: AUDIT_LOG_SINK, useExisting: LogService },
  ],
  exports: [LogService, AUDIT_LOG_SINK, OnlineService, JobService, ServerService, MonWorkerRegistryService, MonTrendSamplerService, MonProcessMetricsService, MonCronTrackerService, PerfTracerService],
})
export class MonitorModule {}
