import { Body, Controller, Get, HttpCode, Post, Put, Query, Req, UseGuards } from '@nestjs/common'
import { Throttle } from '@nestjs/throttler'
import { Request, RequestHandler } from 'express'
import { json } from 'express'

import * as decorators from 'src/common/decorators'
import { PlatformAdminGuard } from 'src/modules/system/sys_tenant_platform_admin.guard'
import { MonFrontendQueryDto } from './monitor.dto'
import { FrontendObservabilityService } from './frontend_observability.service'
import { frontendOriginAllowed } from './frontend_observability_rules'

export const frontendTelemetryBodyParser: RequestHandler = (request, response, next) => {
  if (request.method !== 'POST') return next()
  if (!request.is('application/json')) { response.status(415).json({ code: 415, msg: '性能上报仅支持 application/json' }); return }
  return json({ limit: 65536 })(request, response, next)
}

// 公共采集预检只使用已注册来源,不扩大管理接口的全局 CORS 配置.
export const frontendTelemetryCors = (service: FrontendObservabilityService, prefix: string): RequestHandler => {
  const paths = new Set([prefix, '/api', '/api-go', '/api-nest'].map(value => '/' + value.replace(/^\/+|\/+$/g, '') + '/monitor/frontend/events'))
  return (request, response, next) => {
    if (!['POST', 'OPTIONS'].includes(request.method) || !paths.has(request.path)) return next()
    const origin = request.get('origin') ?? '', ownOrigin = request.protocol + '://' + request.get('host')
    void service.getConfig().then(config => {
      if (!config.projects.some(project => frontendOriginAllowed(config, project.id, origin, ownOrigin))) {
        response.status(403).json({ code: 403, msg: '来源未开启前端性能采集' })
        return
      }
      response.setHeader('Access-Control-Allow-Origin', origin)
      response.vary('Origin')
      response.setHeader('Access-Control-Allow-Methods', 'POST, OPTIONS')
      response.setHeader('Access-Control-Allow-Headers', 'Content-Type')
      response.setHeader('Access-Control-Max-Age', '600')
      if (request.method === 'OPTIONS') { response.status(204).end(); return }
      next()
    }).catch(next)
  }
}

@Controller('monitor/frontend')
@decorators.TenantIgnore()
@UseGuards(PlatformAdminGuard)
export class FrontendObservabilityController {
  constructor(private readonly service: FrontendObservabilityService) {}

  @Post('events') @HttpCode(200) @decorators.Public() @Throttle({ default: { limit: 120, ttl: 60000 } })
  ingest(@Body() input: unknown, @Req() request: Request) {
    return this.service.ingest(input, request.get('origin') ?? '', request.protocol + '://' + request.get('host'))
  }

  @Get('config') @decorators.RequiresPermissions('monitor:frontend:list')
  config() { return this.service.getConfig(true) }

  @Put('config') @decorators.RequiresPermissions('monitor:frontend:edit')
  @decorators.Log({ title: '前端性能监控', businessType: decorators.BusinessTypeEnum.update })
  saveConfig(@Body() input: unknown) { return this.service.saveConfig(input) }

  @Get('summary') @decorators.RequiresPermissions('monitor:frontend:list')
  summary(@Query() query: MonFrontendQueryDto) { return this.service.summary(query) }

  @Get('events') @decorators.RequiresPermissions('monitor:frontend:list')
  events(@Query() query: MonFrontendQueryDto) { return this.service.events(query) }

  @Get('alerts') @decorators.RequiresPermissions('monitor:frontend:list')
  alerts(@Query() query: MonFrontendQueryDto) { return this.service.alertHistory(query) }
}
