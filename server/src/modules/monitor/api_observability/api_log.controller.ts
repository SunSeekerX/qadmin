import { Body, Controller, Delete, Get, HttpCode, Post, Put, Query, Req } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'
import { Throttle } from '@nestjs/throttler'
import type { Request } from 'express'

import * as decorators from 'src/common/decorators'
import * as dtos from './api_log.dto'
import { ApiAccessService } from './api_access.service'
import { ApiErrorService } from './api_error.service'

@ApiTags('API 访问日志')
@Controller('monitor/api-access')
export class ApiAccessController {
  constructor(private readonly service: ApiAccessService) {}

  @Get('logs') @decorators.RequiresPermissions('monitor:api_access:list')
  list(@Query() query: dtos.MonApiAccessQueryDto) { return this.service.list(query) }

  @Post('logs/batch-delete') @decorators.RequiresPermissions('monitor:api_access:edit')
  @decorators.Log({ title: 'API 访问日志', businessType: decorators.BusinessTypeEnum.delete })
  deleteLogs(@Body() input: dtos.MonApiAccessDeleteDto) { return this.service.deleteLogs(input.records) }

  @Delete('logs') @decorators.RequiresPermissions('monitor:api_access:edit')
  @decorators.Log({ title: 'API 访问日志', businessType: decorators.BusinessTypeEnum.clean })
  clearLogs() { return this.service.clearLogs() }

  @Get('config') @decorators.RequiresPermissions('monitor:api_access:list')
  getConfig() { return this.service.getConfig() }

  @Put('config') @decorators.RequiresPermissions('monitor:api_access:edit')
  @decorators.Log({ title: 'API 访问监控', businessType: decorators.BusinessTypeEnum.update })
  saveConfig(@Body() input: dtos.MonApiAccessConfigDto) { return this.service.saveConfig(input) }
}

@ApiTags('全局错误日志')
@Controller('monitor/errors')
export class ApiErrorController {
  constructor(private readonly service: ApiErrorService) {}

  @Post('client-events') @decorators.Public() @HttpCode(202)
  @Throttle({ default: { limit: 30, ttl: 60000 } })
  ingest(@Body() input: dtos.FrontendErrorBatchDto, @Req() request: Request) {
    return this.service.recordFrontendEvents(input.events, request)
  }

  @Get('logs') @decorators.RequiresPermissions('monitor:errors:list')
  list(@Query() query: dtos.ObservabilityErrorQueryDto) { return this.service.query(query) }

  @Post('logs/batch-delete') @decorators.RequiresPermissions('monitor:errors:edit')
  @decorators.Log({ title: '错误日志', businessType: decorators.BusinessTypeEnum.delete })
  deleteLogs(@Body() input: dtos.ObservabilityErrorDeleteDto) { return this.service.deleteLogs(input.records) }

  @Delete('logs') @decorators.RequiresPermissions('monitor:errors:edit')
  @decorators.Log({ title: '错误日志', businessType: decorators.BusinessTypeEnum.clean })
  clearLogs() { return this.service.clearLogs() }
}
