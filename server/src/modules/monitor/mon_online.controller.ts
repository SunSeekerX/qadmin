/*
https://docs.nestjs.com/controllers#controllers
*/

import { Controller, Delete, Get, Param, Query } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { ReqMonOnlineDto, ResMonOnlineDto } from './monitor.dto'
import { OnlineService } from './mon_online.service'
@ApiTags('在线用户')
@Controller('monitor/online')
export class OnlineController {
  constructor(private readonly onlineService: OnlineService) {}
  /* 查询在线用户 */
  @Get('list')
  @decorators.RequiresPermissions('monitor:online:query')
  @decorators.ApiDataResponse(decorators.typeEnum.objectArr, ResMonOnlineDto)
  async online(@Query() reqOnline: ReqMonOnlineDto) {
    return this.onlineService.online(reqOnline)
  }

  /* 强退 */
  @Delete(':tokenKey')
  @decorators.RequiresPermissions('monitor:online:forceLogout')
  @decorators.Log({
    title: '强退用户',
    businessType: decorators.BusinessTypeEnum.force,
  })
  async deletOnline(@Param('tokenKey') tokenKey: string) {
    await this.onlineService.deletOnline(tokenKey)
  }
}
