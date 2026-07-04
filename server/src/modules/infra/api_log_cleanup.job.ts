import { Injectable, Logger, OnModuleInit } from '@nestjs/common'
import { Cron } from '@nestjs/schedule'

import { env } from 'src/common/env'
import { JobLockTTL } from 'src/modules/sys_redis_keys'
import { MonCronTrackerService } from 'src/modules/monitor/mon_cron_tracker.service'
import { ApiLogService } from './api_log.service'

@Injectable()
export class ApiLogCleanupJob implements OnModuleInit {
  private readonly logger = new Logger(ApiLogCleanupJob.name)

  constructor(
    private readonly apiLogService: ApiLogService,
    private readonly cronTracker: MonCronTrackerService,
  ) {}

  onModuleInit() {
    this.cronTracker.register('infra.apiLogCleanup', { group: 'infra', description: 'API 日志清理（每天 02:00）', cronExpr: '0 0 2 * * *' })
  }

  @Cron('0 0 2 * * *', { name: 'apiLogCleanup', timeZone: env.bizTimezone })
  async handle(): Promise<void> {
    try {
      await this.cronTracker.trackWithLock('infra.apiLogCleanup', async () => {
        const accessDays = env.apiAccessLogRetentionDays
        const errorDays = env.apiErrorLogRetentionDays
        this.logger.debug(`[apiLogCleanup] start accessDays=${accessDays} errorDays=${errorDays}`)
        if (accessDays > 0) {
          const deleted = await this.apiLogService.cleanAccessBefore(daysAgo(accessDays))
          this.logger.log(`[apiLogCleanup] access deleted=${deleted}`)
        }
        if (errorDays > 0) {
          const deleted = await this.apiLogService.cleanErrorBefore(daysAgo(errorDays))
          this.logger.log(`[apiLogCleanup] error deleted=${deleted}`)
        }
      }, JobLockTTL.API_LOG_CLEANUP_MS)
    } catch (e) {
      this.logger.error(e instanceof Error ? `[apiLogCleanup] 清理失败\n${e.stack || e.message}` : '[apiLogCleanup] 清理失败')
    }
  }
}

// 当前时间往前 n 天
const daysAgo = (days: number): Date => new Date(Date.now() - days * 24 * 60 * 60 * 1000)
