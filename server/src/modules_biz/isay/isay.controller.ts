import { Body, Controller, Delete, Get, Param, Post, Put, Query } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe, UserInfoPipe } from 'src/common/pipes'
import * as dtos from './isay.dto'
import { BizIsay } from './isay.entities'
import { IsayService } from './isay.service'

@ApiTags('随言')
@Controller('isay')
export class IsayController {
  constructor(private readonly isayService: IsayService) {}

  @decorators.RepeatSubmit()
  @Post()
  @decorators.RequiresPermissions('biz:isay:add')
  async add(@Body() dto: dtos.ReqAddIsayDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    dto.createBy = dto.updateBy = userName
    await this.isayService.add(dto)
  }

  @decorators.Public()
  @Get('public')
  @decorators.ApiPaginatedResponse(BizIsay)
  async publicList(@Query(PaginationPipe) dto: dtos.ReqIsayListDto) {
    dto.status = '0'
    return await this.isayService.publicList(dto)
  }

  @Get('list')
  @decorators.RequiresPermissions('biz:isay:query')
  @decorators.ApiPaginatedResponse(BizIsay)
  async list(@Query(PaginationPipe) dto: dtos.ReqIsayListDto) {
    return await this.isayService.list(dto)
  }

  @Get(':id')
  @decorators.RequiresPermissions('biz:isay:query')
  @decorators.ApiDataResponse(decorators.typeEnum.object, BizIsay)
  async one(@Param('id') id: number) {
    return await this.isayService.findById(id)
  }

  @decorators.RepeatSubmit()
  @Put()
  @decorators.RequiresPermissions('biz:isay:edit')
  async update(@Body() dto: dtos.ReqUpdateIsayDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    dto.updateBy = userName
    await this.isayService.update(dto)
  }

  @Delete(':ids')
  @decorators.RequiresPermissions('biz:isay:remove')
  async delete(@Param('ids') ids: string) {
    await this.isayService.delete(ids.split(','))
  }
}
