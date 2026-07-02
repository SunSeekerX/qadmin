/*
https://docs.nestjs.com/controllers#controllers
*/

import { Body, Controller, Delete, Get, Param, Post, Put, Query } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe, UserInfoPipe } from 'src/common/pipes'
import { ReqAddSysNoticeDto, ReqSysNoeiceList } from './system.dto'
import { SysNotice } from './system.entities'
import { NoticeService } from './sys_notice.service'

@ApiTags('通知公告')
@Controller('system/notice')
export class NoticeController {
  constructor(private readonly noticeService: NoticeService) {}
  /* 新增公告 */
  @decorators.RepeatSubmit()
  @Post()
  @decorators.RequiresPermissions('system:notice:add')
  @decorators.Log({
    title: '通知公告',
    businessType: decorators.BusinessTypeEnum.insert,
  })
  async add(@Body() reqAddNoticeDto: ReqAddSysNoticeDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    reqAddNoticeDto.createBy = reqAddNoticeDto.updateBy = userName
    await this.noticeService.addOrUpdate(reqAddNoticeDto)
  }

  /* 分页查询公告 */
  @Get('list')
  @decorators.RequiresPermissions('system:notice:query')
  @decorators.ApiPaginatedResponse(SysNotice)
  async list(@Query(PaginationPipe) reqNoeiceList: ReqSysNoeiceList) {
    return this.noticeService.list(reqNoeiceList)
  }

  /* 通过id查询公告 */
  @Get(':noticeId')
  @decorators.RequiresPermissions('system:notice:query')
  @decorators.ApiDataResponse(decorators.typeEnum.object, SysNotice)
  async one(@Param('noticeId') noticeId: number) {
    const notice = await this.noticeService.findById(noticeId)
    return notice
  }

  /* 更新公告 */
  @decorators.RepeatSubmit()
  @Put()
  @decorators.RequiresPermissions('system:notice:edit')
  @decorators.Log({
    title: '通知公告',
    businessType: decorators.BusinessTypeEnum.update,
  })
  async update(@Body() notice: SysNotice, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    notice.updateBy = userName
    await this.noticeService.addOrUpdate(notice)
  }

  /* 删除公告 */
  @Delete(':noticeIds')
  @decorators.RequiresPermissions('system:notice:remove')
  @decorators.Log({
    title: '通知公告',
    businessType: decorators.BusinessTypeEnum.delete,
  })
  async delete(@Param('noticeIds') noticeIds: string) {
    await this.noticeService.delete(noticeIds.split(','))
  }
}
