import { Controller, Get, Req, Res } from '@nestjs/common'
import { ApiTags, ApiOperation } from '@nestjs/swagger'
import type { Request, Response } from 'express'

import { RequiresPermissions } from 'src/common/decorators'
import { MonDashboardStreamService } from './mon_dashboard_stream.service'

@ApiTags('仪表盘')
@Controller('monitor/dashboard')
export class MonDashboardController {
  constructor(private readonly dashboardStream: MonDashboardStreamService) {}

  @Get('stream')
  @RequiresPermissions('monitor:dashboard:query')
  async stream(@Req() request: Request, @Res() response: Response) {
    return this.dashboardStream.streamResponse(request, response, false)
  }

  @Get('worker-stream')
  @RequiresPermissions('monitor:resource:list')
  async workerStream(@Req() request: Request, @Res() response: Response) {
    return this.dashboardStream.streamResponse(request, response, true)
  }

  // 仪表盘全量数据（单接口聚合）。返回 MySQL/Redis 状态、主机/IP、磁盘、进程 cwd/argv 等运维内部信息，属敏感运行面，
  // 必须挂 monitor:dashboard:query（对齐 Go/Rust/py/java/kotlin）。前端首页按同权限优雅降级：有权限才拉取展示，
  // 无权限显示欢迎态、不调用本接口（见 server_admin_ui/src/views/dashboard.vue），既不泄露也不 403。
  @Get()
  @RequiresPermissions('monitor:dashboard:query')
  @ApiOperation({ summary: '仪表盘全量数据' })
  async getAll() {
    return this.dashboardStream.getAll()
  }
}
