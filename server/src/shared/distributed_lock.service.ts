import { Injectable, Logger } from '@nestjs/common'
import { InjectRedis } from '@nestjs-modules/ioredis'
import Redis from 'ioredis'
import { randomBytes } from 'crypto'

import { LUA_LOCK_RENEW, LUA_LOCK_RELEASE } from './lua_scripts'

@Injectable()
export class DistributedLockService {
  private readonly logger = new Logger(DistributedLockService.name)
  private lockRenewSha: string
  private lockReleaseSha: string

  constructor(@InjectRedis() private readonly redis: Redis) {}

  async onModuleInit() {
    this.lockRenewSha = await this.redis.script('LOAD', LUA_LOCK_RENEW) as string
    this.lockReleaseSha = await this.redis.script('LOAD', LUA_LOCK_RELEASE) as string
  }

  // 生成 16 字节随机 owner token
  private generateToken = () => randomBytes(16).toString('hex')

  // 尝试获取锁，返回 owner token 或 null
  async tryAcquire(lockKey: string, ttlMs: number): Promise<string | null> {
    const token = this.generateToken()
    const result = await this.redis.set(lockKey, token, 'PX', ttlMs, 'NX')
    return result === 'OK' ? token : null
  }

  // 续租: compare-and-pexpire
  async renew(lockKey: string, token: string, ttlMs: number): Promise<boolean> {
    const result = await this.redis.evalsha(this.lockRenewSha, 1, lockKey, token, String(ttlMs))
    return result === 1
  }

  // 释放: compare-and-del
  async release(lockKey: string, token: string): Promise<boolean> {
    const result = await this.redis.evalsha(this.lockReleaseSha, 1, lockKey, token, token)
    return result === 1
  }

  // 高级 API: 获取锁 -> 续租 -> 执行 -> 释放
  // TTL/3 周期续租，防止长任务锁过期被其他 worker 重入
  async withLock<T>(lockKey: string, fn: () => Promise<T>, ttlMs = 30_000): Promise<T | null> {
    const token = await this.tryAcquire(lockKey, ttlMs)
    if (!token) return null

    const renewInterval = Math.max(Math.floor(ttlMs / 3), 1000)
    const timer = setInterval(async () => {
      const renewed = await this.renew(lockKey, token, ttlMs).catch(e => { this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)); return false })
      if (!renewed) {
        clearInterval(timer)
        this.logger.warn(`锁续租失败: ${lockKey}`)
      }
    }, renewInterval)

    try {
      return await fn()
    } finally {
      clearInterval(timer)
      await this.release(lockKey, token).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }
  }
}
