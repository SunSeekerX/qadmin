import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable } from '@nestjs/common'
import Redis from 'ioredis'

import { bizError } from 'src/common/i18n/error_code'
import { AdminKeyPrefix } from 'src/modules/sys_redis_keys'
import { cacheList } from './mon_cache.constant'

@Injectable()
export class CacheService {
  constructor(@InjectRedis() private readonly redis: Redis) {}

  getNames() {
    return cacheList
  }

  // 安全边界：cacheName 必须是白名单类别，cacheKey 必须落在某白名单前缀下，否则拒绝
  // 防止绕过 UI 直接读/删 qadmin:workers、分布式锁等运行态 key（破坏多后端协同）
  private assertCacheName(cacheName: string) {
    if (!cacheList.some((item) => item.cacheName === cacheName)) throw bizError('FORBIDDEN')
  }

  private assertCacheKey(cacheKey: string) {
    if (!cacheList.some((item) => cacheKey.startsWith(item.cacheName + ':'))) throw bizError('FORBIDDEN')
  }

  private assertCacheKeyBelongsToName(cacheName: string, cacheKey: string) {
    if (!cacheKey.startsWith(cacheName + ':')) throw bizError('FORBIDDEN')
  }

  // 用 scanStream 替代 KEYS（项目禁用 KEYS 命令）
  async getKeys(cacheName: string) {
    this.assertCacheName(cacheName)
    const keys: string[] = []
    const stream = this.redis.scanStream({ match: `${cacheName}:*`, count: 100 })
    for await (const batch of stream) {
      keys.push(...batch)
    }
    return keys
  }

  // 按 key 类型读值：hash→hgetall、set→smembers、string→get
  async getValue(cacheName: string, cacheKey: string) {
    this.assertCacheName(cacheName)
    this.assertCacheKey(cacheKey)
    this.assertCacheKeyBelongsToName(cacheName, cacheKey)
    let cacheValue: unknown = null
    const keyType = await this.redis.type(cacheKey)
    switch (keyType) {
      case 'hash':
        cacheValue = JSON.stringify(await this.redis.hgetall(cacheKey))
        break
      case 'set':
        cacheValue = await this.redis.smembers(cacheKey)
        break
      case 'string':
        cacheValue = await this.redis.get(cacheKey)
        break
      default:
        cacheValue = null
    }
    return { cacheValue, cacheName, cacheKey }
  }

  // 边扫边删，避免一次性收集海量 key 后单条 del 阻塞 Redis
  async clearCacheName(cacheName: string) {
    this.assertCacheName(cacheName)
    const prefixes = cacheName === AdminKeyPrefix.tokens ? [cacheName, AdminKeyPrefix.sessionToken] : [cacheName]
    for (const prefix of prefixes) {
      const stream = this.redis.scanStream({ match: `${prefix}:*`, count: 100 })
      for await (const batch of stream) {
        if (batch.length) await this.redis.del(...batch)
      }
    }
  }

  async clearCacheKey(cacheKey: string) {
    this.assertCacheKey(cacheKey)
    await this.redis.del(cacheKey)
  }

  async clearCacheAll() {
    return await Promise.all(cacheList.map((item) => this.clearCacheName(item.cacheName)))
  }

  // redis 信息（缓存监控仪表盘）：自解析 INFO 文本，不引入 redis-info 依赖
  async getRedisInfo() {
    const parsed = this.parseInfo(await this.redis.info())
    const dbSize = await this.redis.dbsize()
    return {
      dbSize,
      commandStats: [
        { name: '缓存命中成功', value: parsed.keyspace_hits },
        { name: '缓存命中失败', value: parsed.keyspace_misses },
      ],
      info: parsed,
    }
  }

  // redis INFO 文本 → 对象（跳过 # 注释与空行，按首个冒号分隔）
  private parseInfo(info: string) {
    const result: Record<string, string> = {}
    for (const line of info.split('\n')) {
      const trimmed = line.trim()
      if (!trimmed || trimmed.startsWith('#')) continue
      const idx = trimmed.indexOf(':')
      if (idx === -1) continue
      result[trimmed.slice(0, idx)] = trimmed.slice(idx + 1)
    }
    return result
  }
}
