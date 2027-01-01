import { ScheduleModule, SchedulerRegistry } from '@nestjs/schedule'
import { Global, Logger, Module, OnApplicationBootstrap } from '@nestjs/common'
import { TypeOrmModule } from '@nestjs/typeorm'
import { RedisModule } from '@nestjs-modules/ioredis'

import { env } from 'src/common/env'
import { TypeOrmSlowQueryLogger } from 'src/common/typeorm_slow_query_logger'
import { attachRedisConnLog } from 'src/common/redis_conn_log'
import { TenantSubscriber } from 'src/common/tenant.subscriber'
import { TenantSchemaChecker } from 'src/common/tenant_registry'
import { SharedService } from './shared.service'
import { DistributedLockService } from './distributed_lock.service'
import { ClickHouseService } from './clickhouse.service'

@Global()
@Module({
  imports: [
    ScheduleModule.forRoot(),

    TypeOrmModule.forRoot({
      autoLoadEntities: true,
      type: 'mysql',
      host: env.dbHost,
      port: env.dbPort,
      username: env.dbUser,
      password: env.dbPassword,
      database: env.dbDatabase,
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
  ],
  controllers: [],
  providers: [
    SharedService,
    DistributedLockService,
    ClickHouseService,
    TenantSchemaChecker,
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
