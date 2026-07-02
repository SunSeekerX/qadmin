import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable } from '@nestjs/common'
import { ThrottlerStorage, ThrottlerStorageRecord } from '@nestjs/throttler'

@Injectable()
export class RedisThrottlerStorage implements ThrottlerStorage {
  constructor(@InjectRedis() private readonly redis: Redis) {}

  async increment(key: string, ttl: number, limit: number, blockDuration: number): Promise<ThrottlerStorageRecord> {
    const ttlMs = Math.max(1, ttl)
    const expireSeconds = Math.max(1, Math.ceil(ttlMs / 1000))
    const totalHits = await this.redis.incr(key)
    if (totalHits === 1) await this.redis.expire(key, expireSeconds)
    const timeToExpire = await this.redis.pttl(key)
    const isBlocked = totalHits > limit
    const timeToBlockExpire = isBlocked ? Math.max(timeToExpire, 0) : 0
    void blockDuration
    return {
      totalHits,
      timeToExpire: Math.max(timeToExpire, 0),
      isBlocked,
      timeToBlockExpire,
    }
  }
}
