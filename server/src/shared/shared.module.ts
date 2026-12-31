import { ScheduleModule, SchedulerRegistry } from '@nestjs/schedule'
import { Global, Logger, Module, OnApplicationBootstrap, ValidationPipe } from '@nestjs/common'
import { TypeOrmModule } from '@nestjs/typeorm'
import { RedisModule } from '@nestjs-modules/ioredis'
import { APP_FILTER, APP_GUARD, APP_INTERCEPTOR, APP_PIPE } from '@nestjs/core'
import { ThrottlerModule, ThrottlerStorage } from '@nestjs/throttler'

import { env } from 'src/common/env'
import { RedisThrottlerGuard } from 'src/common/redis_throttler.guard'
import { RedisThrottlerStorage } from 'src/common/redis_throttler_storage'
import { TypeOrmSlowQueryLogger } from 'src/common/typeorm_slow_query_logger'
import { attachRedisConnLog } from 'src/common/redis_conn_log'
import * as interceptors from 'src/common/interceptors'
import { SensitiveInterceptor } from 'src/common/sensitive'
import * as guards from 'src/common/guards'
import { AllExceptionsFilter } from 'src/common/filter'
import { validationError } from 'src/common/i18n/error_code'
import { TenantSubscriber } from 'src/common/tenant.subscriber'
import { TenantSchemaChecker } from 'src/common/tenant_registry'
import { TenantSecurityGuard } from 'src/modules/system/sys_tenant_security.guard'
import { MonitorModule } from 'src/modules/monitor/monitor.module'
import { InfraModule } from 'src/modules/infra/infra.module'
import { ApiObservabilityInterceptor } from 'src/modules/monitor/api_observability/api_log.interceptor'
import { ApiObservabilityModule } from 'src/modules/monitor/api_observability/api_log.module'
import { SharedService } from './shared.service'
import { DistributedLockService } from './distributed_lock.service'
import { ClickHouseService } from './clickhouse.service'

@Global()
@Module({
  imports: [
    /* 连接mysql数据库 */
    // TypeOrmModule.forRootAsync({
    //   useFactory: () => ({
    //     autoLoadEntities: true,
    //     type: configService.get<any>('database.type'),
    //     host: configService.get<string>('database.host'),
    //     port: configService.get<number>('database.port'),
    //     username: configService.get<string>('database.username'),
    //     password: configService.get<string>('database.password'),
    //     database: configService.get<string>('database.database'),
    //     autoLoadModels: configService.get<boolean>('database.autoLoadModels'),
    //     synchronize: configService.get<boolean>('database.synchronize'),
    //     logging: configService.get('database.logging'),
    //   }),
    // }),

    ScheduleModule.forRoot(),

    TypeOrmModule.forRoot({
      autoLoadEntities: true,
      type: 'mysql',
      // type: env.dbType,
      host: env.dbHost,
      port: env.dbPort,
      username: env.dbUser,
      password: env.dbPassword,
      database: env.dbDatabase,
      // autoLoadModels: getEnv<boolean>('DB_AUTO_LOAD_MODELS'),
      synchronize: env.dbSynchronize,
      logging: env.dbLogging,
      maxQueryExecutionTime: 5000,
      logger: new TypeOrmSlowQueryLogger(env.dbLogging),
      subscribers: [TenantSubscriber],
      // TCP keepAlive: 防空闲 MySQL 连接被防火墙/NAT 静默掐断(否则空闲后首条查询失败)
      extra: { enableKeepAlive: true, keepAliveInitialDelay: 0 },
    }),

    /* 连接redis */
    RedisModule.forRoot({
      type: 'single',
      url: `redis://:${env.redisPassword}@${env.redisHost}:${env.redisPort}/${env.redisDb}`,
      options: {
        maxRetriesPerRequest: 3,
        // 永不放弃重连: 指数退避封顶 2s + 0~200ms 抖动(多 worker 错开重连, 防同时重连风暴)
        // 原 times>10 返回 null 会让 ioredis 进入 end 态永久放弃(含全部 duplicate 订阅连接), Redis 恢复后也回不来; 恢复后自动重发排队命令并 re-SUBSCRIBE [人工决策-2026-06-29 16:41:39]
        retryStrategy: (times: number) => Math.min(times * 200, 2000) + Math.floor(Math.random() * 200),
      },
      // 建连即挂连接事件日志(早于任何 error/close, 关掉启动期无监听窗口); duplicate 订阅连接在各自 service 挂
      onClientReady: (client) => attachRedisConnLog(client, 'main'),
    }),
    // RedisModule.forRootAsync({
    //   useFactory: (configService: ConfigService) => configService.get<any>('redis'),
    // }),

    /* 导入速率限制模块   ttl:单位毫秒（新版本）， 表示ttl秒内最多只能请求 limit 次， 避免暴力攻击。*/
    /* 导入速率限制模块   ttl:单位秒钟， 表示ttl秒内最多只能请求 limit 次， 避免暴力攻击。*/
    ThrottlerModule.forRoot([
      {
        ttl: env.throttleTtl,
        limit: env.throttleLimit,
      },
    ]),
    // ThrottlerModule.forRoot({
    //   ttl: 60,
    //   limit: 60,
    // }),

    /* 导入系统日志模块 */
    MonitorModule,
    /* API 访问/错误日志模块 */
    InfraModule,
    ApiObservabilityModule,
  ],
  controllers: [],
  providers: [
    SharedService,
    DistributedLockService,
    ClickHouseService,
    RedisThrottlerStorage,
    TenantSchemaChecker,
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

    //全局异常过滤器
    {
      provide: APP_FILTER,
      useClass: AllExceptionsFilter,
    },

    //全局参数校验管道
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

    //速率限制守卫
    {
      provide: APP_GUARD,
      useClass: RedisThrottlerGuard,
    },

    //jwt守卫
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
    //阻止连续提交守卫
    {
      provide: APP_GUARD,
      useClass: guards.RepeatSubmitGuard,
    },
    //是否演示环境守卫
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
  exports: [SharedService, DistributedLockService, ClickHouseService],
})
export class SharedModule implements OnApplicationBootstrap {
  private readonly logger = new Logger(SharedModule.name)

  constructor(private readonly schedulerRegistry: SchedulerRegistry) {}

  onApplicationBootstrap() {
    if (!env.disableCron) return
    const jobs = this.schedulerRegistry.getCronJobs()
    for (const [name, job] of jobs.entries()) {
      job.stop()
      this.logger.log(`[DISABLE_CRON] 已停止定时任务: ${name}`)
    }
  }
}
