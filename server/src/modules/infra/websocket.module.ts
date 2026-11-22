import { Module } from '@nestjs/common'
import { JwtModule } from '@nestjs/jwt'

import { env } from 'src/common/env'
import { SystemModule } from '../system/system.module'
import { WebsocketService } from './websocket.service'

@Module({
  imports: [SystemModule, JwtModule.register({ secret: env.jwtSecret })],
  providers: [WebsocketService],
  exports: [WebsocketService],
})
export class WebsocketModule {}
