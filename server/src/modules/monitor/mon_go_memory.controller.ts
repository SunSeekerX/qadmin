import { Body, Controller, Get, Put } from '@nestjs/common'

import * as decorators from 'src/common/decorators'
import { UserInfoPipe } from 'src/common/pipes'
import { MonGoMemoryConfigDto } from './monitor.dto'
import { MonGoMemoryService } from './mon_go_memory.service'

@Controller('monitor/go_memory')
@decorators.RequiresRoles('admin')
export class MonGoMemoryController {
  constructor(private readonly service: MonGoMemoryService) {}

  @Get('config')
  getConfig() { return this.service.getConfig() }

  @Put('config')
  @decorators.Log({ title: 'Go 内存软上限', businessType: decorators.BusinessTypeEnum.update })
  saveConfig(
    @Body() input: MonGoMemoryConfigDto,
    @decorators.User(decorators.UserEnum.userName, UserInfoPipe) operator: string,
  ) { return this.service.saveConfig(input, operator) }
}
