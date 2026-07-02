/*
https://docs.nestjs.com/controllers#controllers
*/

import { Body, Controller, Delete, Get, Param, Post, Query, StreamableFile } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe } from 'src/common/pipes'
import { ExcelService } from 'src/modules/common/excel.service'
import { ReqMonLogininforDto, ReqMonOperLogDto } from './monitor.dto'
import { MonLogininfor, MonOperLog } from './monitor.entities'
import { LogService } from './mon_log.service'
@ApiTags('日志管理')
@Controller('monitor')
export class LogController {
  constructor(private readonly logService: LogService, private readonly excelService: ExcelService) {}
  /* 分页查询操作记录 */
  @Get('operlog/list')
  @decorators.RequiresPermissions('monitor:operlog:query')
  @decorators.ApiPaginatedResponse(MonOperLog)
  async operLogList(@Query(PaginationPipe) reqOperLogDto: ReqMonOperLogDto) {
    return await this.logService.operLogList(reqOperLogDto)
  }

  /* 清空操作记录 */
  @Delete('operlog/clean')
  @decorators.RequiresPermissions('monitor:operlog:remove')
  @decorators.Log({
    title: '日志管理',
    businessType: decorators.BusinessTypeEnum.clean,
  })
  async cleanOperLog() {
    await this.logService.cleanOperLog()
  }

  /* 删除操作日志 */
  @Delete('operlog/:operLogIds')
  @decorators.RequiresPermissions('monitor:operlog:remove')
  @decorators.Log({
    title: '日志管理',
    businessType: decorators.BusinessTypeEnum.delete,
  })
  async deleteOperLog(@Param('operLogIds') operLogIds: string) {
    const operLogArr = operLogIds.split(',')
    await this.logService.deleteOperLog(operLogArr)
  }

  /* 导出操作日志 */
  @Post('operlog/export')
  @decorators.RequiresPermissions('monitor:operlog:export')
  @decorators.Keep()
  @decorators.Log({
    title: '日志管理',
    businessType: decorators.BusinessTypeEnum.export,
    isSaveResponseData: false,
  })
  async exportOperlog(@Body(PaginationPipe) reqOperLogDto: ReqMonOperLogDto) {
    const { rows } = await this.logService.operLogList(reqOperLogDto)
    const file = await this.excelService.export(MonOperLog, rows)
    return new StreamableFile(file)
  }

  /* 分页查询登录日志 */
  @Get('logininfor/list')
  @decorators.ApiPaginatedResponse(MonLogininfor)
  @decorators.RequiresPermissions('monitor:logininfor:query')
  async logininforList(@Query(PaginationPipe) reqLogininforDto: ReqMonLogininforDto) {
    return await this.logService.logininforList(reqLogininforDto)
  }

  /* 清空登录日志 */
  @Delete('logininfor/clean')
  @decorators.RequiresPermissions('monitor:logininfor:remove')
  @decorators.Log({
    title: '日志记录',
    businessType: decorators.BusinessTypeEnum.clean,
  })
  async cleanLogininfor() {
    await this.logService.cleanLogininfor()
  }

  /* 删除操作日志 */
  @Delete('logininfor/:logininforIds')
  @decorators.RequiresPermissions('monitor:logininfor:remove')
  @decorators.Log({
    title: '日志记录',
    businessType: decorators.BusinessTypeEnum.delete,
  })
  async deleteLogininfor(@Param('logininforIds') logininforIds: string) {
    const logininforArr = logininforIds.split(',')
    await this.logService.deleteLogininfor(logininforArr)
  }

  /* 导出登录日志 */
  @Post('logininfor/export')
  @decorators.RequiresPermissions('monitor:logininfor:export')
  @decorators.Keep()
  @decorators.Log({
    title: '日志记录',
    businessType: decorators.BusinessTypeEnum.export,
    isSaveResponseData: false,
  })
  async exportLogininfor(@Body(PaginationPipe) reqLogininforDto: ReqMonLogininforDto) {
    const { rows } = await this.logService.logininforList(reqLogininforDto)
    const file = await this.excelService.export(MonLogininfor, rows)
    return new StreamableFile(file)
  }
}
