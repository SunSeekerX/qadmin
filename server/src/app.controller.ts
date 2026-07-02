import { Controller, Get, HttpStatus } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import { AjaxResult } from 'src/common/types'
import { Public } from 'src/common/decorators'

@ApiTags('App')
@Controller()
export class AppController {
  @Get()
  @Public()
  getHello(): AjaxResult {
    return {
      code: HttpStatus.OK,
      msg: 'Ok',
      data: {
        serverTime: new Date().getTime(),
      },
    }
  }
}
