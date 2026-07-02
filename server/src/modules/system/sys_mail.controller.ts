import { Body, Controller, Delete, Get, Param, Post, Put, Query, ParseArrayPipe } from '@nestjs/common'
import { ApiBearerAuth, ApiTags, ApiOperation } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe } from 'src/common/pipes'
import { MailService } from './sys_mail.service'
import * as dtos from './system.dto'

@ApiTags('邮件')
@ApiBearerAuth()
@Controller('system/mail')
export class MailController {
  constructor(private readonly mailService: MailService) {}

  // ========== 账号 ==========

  @Get('account/list')
  @decorators.RequiresPermissions('system:mail-account:query')
  @ApiOperation({ summary: '分页查询账号' })
  async accountList(@Query(PaginationPipe) dto: dtos.ReqSysMailAccountListDto) {
    return this.mailService.accountList(dto)
  }

  @Get('account/enabled-list')
  @ApiOperation({ summary: '启用账号列表（模板下拉）' })
  async accountEnabledList() {
    return this.mailService.accountEnabledList()
  }

  @Get('account/:id')
  @decorators.RequiresPermissions('system:mail-account:query')
  @ApiOperation({ summary: '账号详情' })
  async accountDetail(@Param('id') id: number) {
    return this.mailService.findAccountById(id)
  }

  @Post('account')
  @decorators.RequiresPermissions('system:mail-account:add')
  @decorators.Log({ title: '邮箱账号', businessType: decorators.BusinessTypeEnum.insert })
  @ApiOperation({ summary: '新增账号' })
  async addAccount(@Body() dto: dtos.ReqAddSysMailAccountDto) {
    await this.mailService.addAccount(dto)
  }

  @Put('account')
  @decorators.RequiresPermissions('system:mail-account:edit')
  @decorators.Log({ title: '邮箱账号', businessType: decorators.BusinessTypeEnum.update })
  @ApiOperation({ summary: '编辑账号' })
  async updateAccount(@Body() dto: dtos.ReqUpdateSysMailAccountDto) {
    await this.mailService.updateAccount(dto)
  }

  @Delete('account/:ids')
  @decorators.RequiresPermissions('system:mail-account:remove')
  @ApiOperation({ summary: '删除账号' })
  async deleteAccount(@Param('ids', new ParseArrayPipe({ items: Number, separator: ',' })) ids: number[]) {
    await this.mailService.deleteAccount(ids)
  }

  // ========== 模板 ==========

  @Get('template/list')
  @decorators.RequiresPermissions('system:mail-template:query')
  @ApiOperation({ summary: '分页查询模板' })
  async templateList(@Query(PaginationPipe) dto: dtos.ReqSysMailTemplateListDto) {
    return this.mailService.templateList(dto)
  }

  @Get('template/:id')
  @decorators.RequiresPermissions('system:mail-template:query')
  @ApiOperation({ summary: '模板详情' })
  async templateDetail(@Param('id') id: number) {
    return this.mailService.findTemplateById(id)
  }

  @Post('template')
  @decorators.RequiresPermissions('system:mail-template:add')
  @decorators.Log({ title: '邮件模板', businessType: decorators.BusinessTypeEnum.insert })
  @ApiOperation({ summary: '新增模板' })
  async addTemplate(@Body() dto: dtos.ReqAddSysMailTemplateDto) {
    await this.mailService.addTemplate(dto)
  }

  @Put('template')
  @decorators.RequiresPermissions('system:mail-template:edit')
  @decorators.Log({ title: '邮件模板', businessType: decorators.BusinessTypeEnum.update })
  @ApiOperation({ summary: '编辑模板' })
  async updateTemplate(@Body() dto: dtos.ReqUpdateSysMailTemplateDto) {
    await this.mailService.updateTemplate(dto)
  }

  @Delete('template/:ids')
  @decorators.RequiresPermissions('system:mail-template:remove')
  @ApiOperation({ summary: '删除模板' })
  async deleteTemplate(@Param('ids', new ParseArrayPipe({ items: Number, separator: ',' })) ids: number[]) {
    await this.mailService.deleteTemplate(ids)
  }

  // ========== 日志 / 发送 ==========

  @Get('log/list')
  @decorators.RequiresPermissions('system:mail-log:query')
  @ApiOperation({ summary: '分页查询发送日志' })
  async logList(@Query(PaginationPipe) dto: dtos.ReqSysMailLogListDto) {
    return this.mailService.logList(dto)
  }

  @Post('send-test')
  @decorators.RequiresPermissions('system:mail-template:edit')
  @decorators.Log({ title: '邮件发送测试', businessType: decorators.BusinessTypeEnum.other })
  @ApiOperation({ summary: '发送测试邮件' })
  async sendTest(@Body() dto: dtos.ReqSendSysMailDto) {
    return this.mailService.send(dto.to, dto.templateCode, dto.params)
  }
}
