import Redis from 'ioredis'

import { env } from '@/lib/env'

let redisInstance: Redis | null = null

export const getRedis = (): Redis => {
  if (!redisInstance) {
    redisInstance = new Redis({
      host: env.REDIS_HOST,
      port: env.REDIS_PORT,
      db: env.REDIS_DB,
      password: env.REDIS_PASSWORD || undefined,
      lazyConnect: true,
      maxRetriesPerRequest: 1,
    })
    redisInstance.on('error', () => {}) // 测试环境无 redis 时静默
  }
  return redisInstance
}

export const closeRedis = async () => {
  if (redisInstance) {
    await redisInstance.quit().catch(() => {})
    redisInstance = null
  }
}
