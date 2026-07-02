import { Body, Controller, Delete, Get, Param, Post, Put, Query, ParseArrayPipe } from '@nestjs/common'
import { ApiBearerAuth, ApiTags, ApiOperation } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe } from 'src/common/pipes'
import { NotifyService } from './sys_notify.service'
import * as dtos from './system.dto'

@ApiTags('站内信')
@ApiBearerAuth()
@Controller('system/notify')
export class NotifyController {
  constructor(private readonly notifyService: NotifyService) {}

  // ========== 模板管理 ==========

  @Get('template/list')
  @decorators.RequiresPermissions('system:notify-template:query')
  @ApiOperation({ summary: '分页查询模板' })
  async templateList(@Query(PaginationPipe) dto: dtos.ReqSysNotifyTemplateListDto) {
    return this.notifyService.templateList(dto)
  }

  @Get('template/:id')
  @decorators.RequiresPermissions('system:notify-template:query')
  @ApiOperation({ summary: '模板详情' })
  async templateDetail(@Param('id') id: number) {
    return this.notifyService.findTemplateById(id)
  }

  @Post('template')
  @decorators.RequiresPermissions('system:notify-template:add')
  @decorators.Log({ title: '站内信模板', businessType: decorators.BusinessTypeEnum.insert })
  @ApiOperation({ summary: '新增模板' })
  async addTemplate(@Body() dto: dtos.ReqAddSysNotifyTemplateDto) {
    await this.notifyService.addTemplate(dto)
  }

  @Put('template')
  @decorators.RequiresPermissions('system:notify-template:edit')
  @decorators.Log({ title: '站内信模板', businessType: decorators.BusinessTypeEnum.update })
  @ApiOperation({ summary: '编辑模板' })
  async updateTemplate(@Body() dto: dtos.ReqUpdateSysNotifyTemplateDto) {
    await this.notifyService.updateTemplate(dto)
  }

  @Delete('template/:ids')
  @decorators.RequiresPermissions('system:notify-template:remove')
  @decorators.Log({ title: '站内信模板', businessType: decorators.BusinessTypeEnum.delete })
  @ApiOperation({ summary: '删除模板' })
  async deleteTemplate(@Param('ids', new ParseArrayPipe({ items: Number, separator: ',' })) ids: number[]) {
    await this.notifyService.deleteTemplate(ids)
  }

  @Post('send-test')
  @decorators.RequiresPermissions('system:notify-template:edit')
  @decorators.Log({ title: '站内信发送测试', businessType: decorators.BusinessTypeEnum.other })
  @ApiOperation({ summary: '按模板发送站内信（测试）' })
  async sendTest(@Body() dto: dtos.ReqSendSysNotifyDto) {
    await this.notifyService.send(dto.templateCode, dto.userId, dto.params)
  }

  // ========== 我的消息 ==========

  @Get('message/my-list')
  @ApiOperation({ summary: '我的站内信分页' })
  async myList(@Query(PaginationPipe) dto: dtos.ReqSysMyMessageListDto, @decorators.User(decorators.UserEnum.userId) userId: number) {
    return this.notifyService.myList(userId, dto)
  }

  @Get('message/unread-count')
  @ApiOperation({ summary: '未读数量' })
  async unreadCount(@decorators.User(decorators.UserEnum.userId) userId: number) {
    return this.notifyService.unreadCount(userId)
  }

  @Put('message/read')
  @ApiOperation({ summary: '标记已读' })
  async read(@Body() dto: dtos.ReqSysReadDto, @decorators.User(decorators.UserEnum.userId) userId: number) {
    await this.notifyService.markRead(userId, dto.ids)
  }

  @Put('message/read-all')
  @ApiOperation({ summary: '全部已读' })
  async readAll(@decorators.User(decorators.UserEnum.userId) userId: number) {
    await this.notifyService.markAllRead(userId)
  }

  @Delete('message/:ids')
  @ApiOperation({ summary: '删除我的消息' })
  async deleteMessage(
    @Param('ids', new ParseArrayPipe({ items: Number, separator: ',' })) ids: number[],
    @decorators.User(decorators.UserEnum.userId) userId: number,
  ) {
    await this.notifyService.deleteMessage(userId, ids)
  }
}
