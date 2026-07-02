import { Module } from '@nestjs/common'
import { JwtModule } from '@nestjs/jwt'

import { LoginService } from './login.service'
import { LoginController } from './login.controller'
import { SocialController } from '../system/sys_social.controller'
import { jwtConstants } from '../system/sys_auth.constants'
import { SystemModule } from '../system/system.module'
import { MonitorModule } from '../monitor/monitor.module'
import { env } from 'src/common/env'

@Module({
  imports: [
    JwtModule.register({
      secret: jwtConstants.secret,
      signOptions: { expiresIn: env.tokenPeriod },
    }),
    SystemModule,
    MonitorModule,
  ],
  // SocialController 走社交登录发 token，属登录职责，放 LoginModule（SocialService 由 SystemModule 导出）
  controllers: [LoginController, SocialController],
  providers: [LoginService],
  exports: [LoginService],
})
export class LoginModule {}
