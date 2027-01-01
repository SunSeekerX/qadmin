import { ExistingProvider, MiddlewareConsumer, Module, NestModule, ValidationPipe } from '@nestjs/common'
import { APP_FILTER, APP_GUARD, APP_INTERCEPTOR, APP_PIPE } from '@nestjs/core'
import { ThrottlerModule, ThrottlerStorage } from '@nestjs/throttler'

import { AppController } from 'src/app.controller'
import { env } from 'src/common/env'
import { AllExceptionsFilter } from 'src/common/filter'
import * as guards from 'src/common/guards'
import { validationError } from 'src/common/i18n/error_code'
import { I18nMiddleware } from 'src/common/i18n/i18n'
import * as interceptors from 'src/common/interceptors'
import { RedisThrottlerGuard } from 'src/common/redis_throttler.guard'
import { RedisThrottlerStorage } from 'src/common/redis_throttler_storage'
import { SensitiveInterceptor } from 'src/common/sensitive'
import { TenantMiddleware } from 'src/common/tenant.middleware'
import { TenantSecurityGuard } from 'src/modules/system/sys_tenant_security.guard'
import { ApiObservabilityInterceptor } from 'src/modules/monitor/api_observability/api_log.interceptor'
import { ApiObservabilityModule } from 'src/modules/monitor/api_observability/api_log.module'
import { InfraModule } from 'src/modules/infra/infra.module'

import { SharedModule } from './shared/shared.module'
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
    ThrottlerModule.forRoot([
      {
        ttl: env.throttleTtl,
        limit: env.throttleLimit,
      },
    ]),
    CommonModule,
    LoginModule,
    SystemModule,
    MonitorModule,
    InfraModule,
    ApiObservabilityModule,
    ToolModule,
    NavModule,
    IsayModule,
    ProxyPoolModule,
    WebsocketModule,
  ],
  controllers: [AppController],
  providers: [
    ...aliasProviders,
    RedisThrottlerStorage,
    {
      provide: ThrottlerStorage,
      useExisting: RedisThrottlerStorage,
    },

    {
      provide: APP_INTERCEPTOR,
      useClass: interceptors.LogInterceptor,
    },

    // API 访问日志拦截器（外于响应转换层，tap 可读到包装后的结果码）
    {
      provide: APP_INTERCEPTOR,
      useClass: ApiObservabilityInterceptor,
    },

    // 全局异常过滤器
    {
      provide: APP_FILTER,
      useClass: AllExceptionsFilter,
    },

    // 全局参数校验管道
    {
      provide: APP_PIPE,
      useValue: new ValidationPipe({
        whitelist: true, // 启用白名单，dto中没有声明的属性自动过滤
        transform: true, // 自动类型转换
        // 校验失败统一走 i18n 信封：按 class-validator 约束名自动翻译（DTO 无需逐个加 message），带 errCode=VALIDATION_FAILED
        exceptionFactory: (errors) => {
          const first = errors[0]
          const constraintName = first?.constraints ? Object.keys(first.constraints)[0] : undefined
          const raw = constraintName ? first.constraints[constraintName] : ''
          return validationError(raw, constraintName, first?.property)
        },
      }),
    },

    // 速率限制守卫
    {
      provide: APP_GUARD,
      useClass: RedisThrottlerGuard,
    },

    // jwt守卫
    {
      provide: APP_GUARD,
      useClass: guards.JwtAuthGuard,
    },

    // 租户安全守卫（放 JwtAuthGuard 之后，需 request.user）
    {
      provide: APP_GUARD,
      useClass: TenantSecurityGuard,
    },

    // 角色+权限守卫（合并，1 次 Redis pipeline）
    {
      provide: APP_GUARD,
      useClass: guards.RolePermissionAuthGuard,
    },
    // 阻止连续提交守卫
    {
      provide: APP_GUARD,
      useClass: guards.RepeatSubmitGuard,
    },
    // 是否演示环境守卫
    {
      provide: APP_GUARD,
      useClass: guards.DemoEnvironmentGuard,
    },

    /* 操作日志拦截器 。 注：拦截器中的 handle 从下往上执行（ReponseTransformInterceptor ----> OperationLogInterceptor），返回值值依次传递 */
    {
      provide: APP_INTERCEPTOR,
      useClass: interceptors.OperationLogInterceptor,
    },
    /* 全局返回值转化拦截器 */
    {
      provide: APP_INTERCEPTOR,
      useClass: interceptors.ReponseTransformInterceptor,
    },
    /* 数据权限拦截器 */
    {
      provide: APP_INTERCEPTOR,
      useClass: interceptors.DataScopeInterceptor,
    },
    /* 数据脱敏拦截器（最内层，先对原始出参打码再由响应转换包装） */
    {
      provide: APP_INTERCEPTOR,
      useClass: SensitiveInterceptor,
    },
  ],
})
export class AppModule implements NestModule {
  configure(consumer: MiddlewareConsumer) {
    consumer.apply(TenantMiddleware, I18nMiddleware).forRoutes('{*splat}')
  }
}
