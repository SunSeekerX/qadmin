import { Module } from '@nestjs/common'

import { SystemModule } from '../system/system.module'
import { WebsocketService } from './websocket.service'

@Module({
  imports: [SystemModule],
  providers: [WebsocketService],
  exports: [WebsocketService],
})
export class WebsocketModule {}
