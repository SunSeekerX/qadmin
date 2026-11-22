import { ExistingProvider, MiddlewareConsumer, Module, NestModule } from '@nestjs/common'

import { AppController } from 'src/app.controller'
import { TenantMiddleware } from 'src/common/tenant.middleware'
import { I18nMiddleware } from 'src/common/i18n/i18n'

import { SharedModule } from './shared/shared.module'
import { AppCacheModule } from './modules/cache/cache.module'
import { CommonModule } from './modules/common/common.module'
import { LoginModule } from './modules/login/login.module'
import { SystemModule } from './modules/system/system.module'
import { MonitorModule } from './modules/monitor/monitor.module'
import { ToolModule } from './modules/tool/tool.module'
import { NavModule } from './modules_biz/nav/nav.module'
import { IsayModule } from './modules_biz/isay/isay.module'
import { ProxyPoolModule } from './modules_biz/proxy_pool/proxy_pool.module'
import { JobService } from './modules/monitor/mon_job.service'
import { WebsocketModule } from './modules/infra/websocket.module'

/* 将 provider的类名作为别名，方便定时器调用 */
const providers = [JobService]
function createAliasProviders(): ExistingProvider[] {
  const aliasProviders: ExistingProvider[] = []
  for (const p of providers) {
    aliasProviders.push({
      provide: p.name,
      useExisting: p,
    })
  }
  return aliasProviders
}
const aliasProviders = createAliasProviders()

@Module({
  imports: [
    SharedModule,
    AppCacheModule,
    CommonModule,
    LoginModule,
    SystemModule,
    MonitorModule,
    ToolModule,
    NavModule,
    IsayModule,
    ProxyPoolModule,
    WebsocketModule,
  ],
  controllers: [AppController],
  providers: [...aliasProviders],
})
export class AppModule implements NestModule {
  configure(consumer: MiddlewareConsumer) {
    consumer.apply(TenantMiddleware, I18nMiddleware).forRoutes('{*splat}')
  }
}
