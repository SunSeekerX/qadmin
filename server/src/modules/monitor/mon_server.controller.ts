import { Controller, Get } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import { RequiresPermissions } from 'src/common/decorators'
import { ServerService } from './mon_server.service'

@ApiTags('服务监控')
@Controller('monitor')
export class MonServerController {
  constructor(private readonly serverService: ServerService) {}

  @Get('server')
  @RequiresPermissions('monitor:server:query')
  async data() {
    const [cpu, mem, sys, sysFiles] = await Promise.all([
      this.serverService.getCpu(),
      this.serverService.getMem(),
      this.serverService.getSys(),
      this.serverService.getSysFiles(),
    ])
    return { cpu, mem, sys, sysFiles, node: this.serverService.getNode() }
  }
}
