import { Controller, Delete, Get, Param, Put, Query } from '@nestjs/common'
import { ApiBearerAuth, ApiTags, ApiOperation } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe } from 'src/common/pipes'
import { ApiLogService } from './api_log.service'
import * as dtos from './infra.dto'

@ApiTags('API日志')
@ApiBearerAuth()
@Controller('infra/api-log')
export class ApiLogController {
  constructor(private readonly apiLogService: ApiLogService) {}

  @Get('access/list')
  @decorators.RequiresPermissions('infra:api-access-log:query')
  @ApiOperation({ summary: '分页查询访问日志' })
  async accessList(@Query(PaginationPipe) dto: dtos.ReqInfraApiAccessLogListDto) {
    return this.apiLogService.accessList(dto)
  }

  @Get('error/list')
  @decorators.RequiresPermissions('infra:api-error-log:query')
  @ApiOperation({ summary: '分页查询错误日志' })
  async errorList(@Query(PaginationPipe) dto: dtos.ReqInfraApiErrorLogListDto) {
    return this.apiLogService.errorList(dto)
  }

  @Put('error/:id/process')
  @decorators.RequiresPermissions('infra:api-error-log:edit')
  @decorators.Log({ title: 'API错误日志', businessType: decorators.BusinessTypeEnum.update })
  @ApiOperation({ summary: '更新错误日志处理状态（1已处理 2已忽略）' })
  async process(@Param('id') id: number, @Query('status') status: string) {
    await this.apiLogService.updateErrorProcess(id, status)
  }

  @Delete('access/clean')
  @decorators.RequiresPermissions('infra:api-access-log:remove')
  @decorators.Log({ title: 'API访问日志', businessType: decorators.BusinessTypeEnum.clean })
  @ApiOperation({ summary: '清空访问日志' })
  async clean() {
    await this.apiLogService.cleanAccess()
  }
}
