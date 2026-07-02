import { Controller, Get, Query } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import { WORKER_ID } from 'src/common/worker'
import { RequiresPermissions } from 'src/common/decorators'
import { MonWorkerRegistryService } from './mon_worker_registry.service'
import { MonTrendSamplerService } from './mon_trend_sampler.service'

@ApiTags('Worker 监控')
@Controller('monitor/worker')
export class MonWorkerController {
  constructor(
    private readonly workerRegistry: MonWorkerRegistryService,
    private readonly trendSampler: MonTrendSamplerService,
  ) {}

  @Get('list')
  @RequiresPermissions('monitor:resource:list')
  async getWorkerList() {
    return this.workerRegistry.getWorkerList()
  }

  @Get('metrics')
  @RequiresPermissions('monitor:resource:list')
  async getAllWorkerMetrics() {
    return this.workerRegistry.getAllWorkerMetrics()
  }

  @Get('trends')
  @RequiresPermissions('monitor:resource:list')
  async getTrends(@Query('workerId') workerId?: string) {
    if (!workerId) return this.trendSampler.getTrends()
    const onlineWorkers = await this.workerRegistry.getOnlineWorkers()
    if (workerId === 'all') {
      const otherWorkers = onlineWorkers.filter(w => w !== WORKER_ID)
      const remoteTrends = await this.trendSampler.getAllWorkerTrends(otherWorkers)
      remoteTrends[WORKER_ID] = this.trendSampler.getTrends()
      return remoteTrends
    }
    if (workerId === WORKER_ID) return this.trendSampler.getTrends()
    const result = await this.trendSampler.getAllWorkerTrends([workerId])
    return result[workerId] ?? null
  }
}
