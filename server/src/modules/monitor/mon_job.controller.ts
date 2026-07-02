/*
https://docs.nestjs.com/controllers#controllers
*/

import { Body, Controller, Delete, Get, Param, Post, Put, Query, StreamableFile } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe, UserInfoPipe } from 'src/common/pipes'
import { ExcelService } from 'src/modules/common/excel.service'
import * as dtos from './monitor.dto'
import { MonJob, MonJobLog } from './monitor.entities'
import { JobService } from './mon_job.service'

@ApiTags('任务管理')
@Controller('monitor')
export class JobController {
  constructor(private readonly jobService: JobService, private readonly excelService: ExcelService) {}

  /* 新增任务 */
  @decorators.RepeatSubmit()
  @Post('job')
  @decorators.RequiresPermissions('monitor:job:add')
  async addJob(@Body() reqAddJob: dtos.ReqAddMonJobDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    reqAddJob.createBy = reqAddJob.updateBy = userName
    await this.jobService.addJob(reqAddJob)
  }

  /* 分页查询任务列表 */
  @Get('job/list')
  @decorators.RequiresPermissions('monitor:job:query')
  @decorators.ApiPaginatedResponse(MonJob)
  async jobList(@Query(PaginationPipe) reqJobListDto: dtos.ReqMonJobListDto) {
    return this.jobService.jobList(reqJobListDto)
  }

  /* 通过id查询任务 */
  @Get('job/:jobId')
  @decorators.RequiresPermissions('monitor:job:query')
  @decorators.ApiDataResponse(decorators.typeEnum.object, MonJob)
  async oneJob(@Param('jobId') jobId: number) {
    const job = await this.jobService.oneJob(jobId)
    return job
  }

  /* 编辑任务 */
  @decorators.RepeatSubmit()
  @Put('job')
  @decorators.RequiresPermissions('monitor:job:edit')
  async updataJob(@Body() job: MonJob, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    job.updateBy = userName
    await this.jobService.updataJob(job)
  }

  /* 执行一次 */
  @decorators.RepeatSubmit()
  @Put('job/run')
  @decorators.RequiresPermissions('monitor:job:edit')
  async run(@Body() reqJobRunDto: dtos.ReqMonJobRunDto) {
    const job = await this.jobService.oneJob(reqJobRunDto.jobId)
    await this.jobService.once(job)
  }

  /* 删除任务 */
  @Delete('job/:jobIds')
  @decorators.RequiresPermissions('monitor:job:remove')
  async deleteJob(@Param('jobIds') jobIds: string) {
    await this.jobService.deleteJob(jobIds.split(','))
  }

  /* 更改任务状态 */
  @decorators.RepeatSubmit()
  @Put('job/changeStatus')
  @decorators.RequiresPermissions('monitor:job:changeStatus')
  async changeStatus(
    @Body() reqChangStatusDto: dtos.ReqMonJobChangeStatusDto,
    @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string,
  ) {
    await this.jobService.changeStatus(reqChangStatusDto, userName)
  }

  /* 导出定时任务 */
  @decorators.RepeatSubmit()
  @Post('job/export')
  @decorators.RequiresPermissions('monitor:job:export')
  @decorators.Keep()
  async exportJob(@Body(PaginationPipe) reqJobListDto: dtos.ReqMonJobListDto) {
    const { rows } = await this.jobService.jobList(reqJobListDto)
    const file = await this.excelService.export(MonJob, rows)
    return new StreamableFile(file)
  }

  /* 分页查询任务调度日志 */
  @Get('jobLog/list')
  @decorators.RequiresPermissions('monitor:job:query')
  @decorators.ApiPaginatedResponse(MonJobLog)
  async jobLogList(@Query(PaginationPipe) reqJobLogList: dtos.ReqMonJobLogListDto) {
    return await this.jobService.jobLogList(reqJobLogList)
  }

  /* 清空任务调度日志 */
  @Delete('jobLog/clean')
  @decorators.RequiresPermissions('monitor:job:remove')
  async cleanJobLog() {
    await this.jobService.cleanJobLog()
  }

  /* 删除任务调度日志 */
  @Delete('jobLog/:jobLogIds')
  @decorators.RequiresPermissions('monitor:job:remove')
  async deleteJogLog(@Param('jobLogIds') jobLogIds: string) {
    await this.jobService.deleteJogLog(jobLogIds.split(','))
  }

  /* 导出定时任务日志 */
  @decorators.RepeatSubmit()
  @Post('jobLog/export')
  @decorators.RequiresPermissions('monitor:job:export')
  @decorators.Keep()
  async exportJobLog(@Body(PaginationPipe) reqJobLogList: dtos.ReqMonJobLogListDto) {
    const { rows } = await this.jobService.jobLogList(reqJobLogList)
    const file = await this.excelService.export(MonJobLog, rows)
    return new StreamableFile(file)
  }
}
