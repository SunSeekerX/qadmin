import { Module, Global } from '@nestjs/common'
import { CacheModule } from '@nestjs/cache-manager'
import type { CacheModuleOptions } from '@nestjs/cache-manager'
import * as redisStore from 'cache-manager-redis-store'
import type { RedisClientOptions } from 'redis'

import { env } from 'src/common/env'
import { CacheService } from './cache.service'

const cacheModuleOptions: CacheModuleOptions = {
  store: 'memory',
  // ttl: 5,
  // max: 100,
  isGlobal: true,
}

if (env.isUsingRedis) {
  Object.assign(cacheModuleOptions, {
    store: redisStore,
    host: env.redisHost,
    port: env.redisPort,
    auth_pass: env.redisPassword,
    db: env.redisDb,
  })
}

@Global()
@Module({
  imports: [CacheModule.register<RedisClientOptions>(cacheModuleOptions)],
  providers: [CacheService],
  exports: [CacheService],
})
export class AppCacheModule {}
