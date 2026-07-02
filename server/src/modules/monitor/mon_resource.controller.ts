import { Controller, Get, Query } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import { RequiresPermissions } from 'src/common/decorators'
import { MonResourceMonitorService } from './mon_resource_monitor.service'
import { MonTableSizeTrendDto, MonRedisMemoryHistoryDto } from './monitor.dto'

@ApiTags('资源监控')
@Controller('monitor/resource')
export class MonResourceController {
  constructor(private readonly resourceMonitor: MonResourceMonitorService) {}

  @Get('table-sizes')
  @RequiresPermissions('monitor:resource:list')
  async getTableSizes() {
    return this.resourceMonitor.getLatestTableSizes()
  }

  @Get('table-sizes/trend')
  @RequiresPermissions('monitor:resource:list')
  async getTableSizeTrend(@Query() dto: MonTableSizeTrendDto) {
    return this.resourceMonitor.getTableSizeTrend(dto.tableName, dto.days ?? 7)
  }

  @Get('redis-memory')
  @RequiresPermissions('monitor:resource:list')
  async getRedisMemory() {
    return this.resourceMonitor.getLatestRedisMemory()
  }

  @Get('redis-memory/history')
  @RequiresPermissions('monitor:resource:list')
  async getRedisMemoryHistory(@Query() dto: MonRedisMemoryHistoryDto) {
    return this.resourceMonitor.getRedisMemoryHistory(dto.limit ?? 24)
  }
}
