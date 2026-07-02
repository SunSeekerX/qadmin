import { Body, Controller, Delete, Get, Param, Post, Put, Query, ParseArrayPipe } from '@nestjs/common'
import { ApiBearerAuth, ApiTags, ApiOperation } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe } from 'src/common/pipes'
import { SmsService } from './sys_sms.service'
import * as dtos from './system.dto'

@ApiTags('短信')
@ApiBearerAuth()
@Controller('system/sms')
export class SmsController {
  constructor(private readonly smsService: SmsService) {}

  // ========== 渠道 ==========

  @Get('channel/list')
  @decorators.RequiresPermissions('system:sms-channel:query')
  @ApiOperation({ summary: '分页查询渠道' })
  async channelList(@Query(PaginationPipe) dto: dtos.ReqSysSmsChannelListDto) {
    return this.smsService.channelList(dto)
  }

  @Get('channel/enabled-list')
  @ApiOperation({ summary: '启用渠道列表（模板下拉）' })
  async channelEnabledList() {
    return this.smsService.channelEnabledList()
  }

  @Get('channel/:id')
  @decorators.RequiresPermissions('system:sms-channel:query')
  @ApiOperation({ summary: '渠道详情' })
  async channelDetail(@Param('id') id: number) {
    return this.smsService.findChannelById(id)
  }

  @Post('channel')
  @decorators.RequiresPermissions('system:sms-channel:add')
  @decorators.Log({ title: '短信渠道', businessType: decorators.BusinessTypeEnum.insert })
  @ApiOperation({ summary: '新增渠道' })
  async addChannel(@Body() dto: dtos.ReqAddSysSmsChannelDto) {
    await this.smsService.addChannel(dto)
  }

  @Put('channel')
  @decorators.RequiresPermissions('system:sms-channel:edit')
  @decorators.Log({ title: '短信渠道', businessType: decorators.BusinessTypeEnum.update })
  @ApiOperation({ summary: '编辑渠道' })
  async updateChannel(@Body() dto: dtos.ReqUpdateSysSmsChannelDto) {
    await this.smsService.updateChannel(dto)
  }

  @Delete('channel/:ids')
  @decorators.RequiresPermissions('system:sms-channel:remove')
  @ApiOperation({ summary: '删除渠道' })
  async deleteChannel(@Param('ids', new ParseArrayPipe({ items: Number, separator: ',' })) ids: number[]) {
    await this.smsService.deleteChannel(ids)
  }

  // ========== 模板 ==========

  @Get('template/list')
  @decorators.RequiresPermissions('system:sms-template:query')
  @ApiOperation({ summary: '分页查询模板' })
  async templateList(@Query(PaginationPipe) dto: dtos.ReqSysSmsTemplateListDto) {
    return this.smsService.templateList(dto)
  }

  @Get('template/:id')
  @decorators.RequiresPermissions('system:sms-template:query')
  @ApiOperation({ summary: '模板详情' })
  async templateDetail(@Param('id') id: number) {
    return this.smsService.findTemplateById(id)
  }

  @Post('template')
  @decorators.RequiresPermissions('system:sms-template:add')
  @decorators.Log({ title: '短信模板', businessType: decorators.BusinessTypeEnum.insert })
  @ApiOperation({ summary: '新增模板' })
  async addTemplate(@Body() dto: dtos.ReqAddSysSmsTemplateDto) {
    await this.smsService.addTemplate(dto)
  }

  @Put('template')
  @decorators.RequiresPermissions('system:sms-template:edit')
  @decorators.Log({ title: '短信模板', businessType: decorators.BusinessTypeEnum.update })
  @ApiOperation({ summary: '编辑模板' })
  async updateTemplate(@Body() dto: dtos.ReqUpdateSysSmsTemplateDto) {
    await this.smsService.updateTemplate(dto)
  }

  @Delete('template/:ids')
  @decorators.RequiresPermissions('system:sms-template:remove')
  @ApiOperation({ summary: '删除模板' })
  async deleteTemplate(@Param('ids', new ParseArrayPipe({ items: Number, separator: ',' })) ids: number[]) {
    await this.smsService.deleteTemplate(ids)
  }

  // ========== 日志 / 发送 ==========

  @Get('log/list')
  @decorators.RequiresPermissions('system:sms-log:query')
  @ApiOperation({ summary: '分页查询发送日志' })
  async logList(@Query(PaginationPipe) dto: dtos.ReqSysSmsLogListDto) {
    return this.smsService.logList(dto)
  }

  @Post('send-test')
  @decorators.RequiresPermissions('system:sms-template:edit')
  @decorators.Log({ title: '短信发送测试', businessType: decorators.BusinessTypeEnum.other })
  @ApiOperation({ summary: '发送测试短信' })
  async sendTest(@Body() dto: dtos.ReqSendSysSmsDto) {
    return this.smsService.sendSms(dto.mobile, dto.templateCode, dto.params)
  }
}
