import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable } from '@nestjs/common'

import { PaginatedDto } from 'src/common/base_dto'
import { AdminKeys, AdminKeyPrefix, AdminOnlineFields } from 'src/modules/sys_redis_keys'
import { ReqMonOnlineDto, ResMonOnlineDto } from './monitor.dto'

@Injectable()
export class OnlineService {
  constructor(@InjectRedis() private readonly redis: Redis) {}

  async online({ ipaddr = '', userName = '' }: ReqMonOnlineDto): Promise<PaginatedDto<ResMonOnlineDto>> {
    const allOnline: ResMonOnlineDto[] = []
    const stream = this.redis.scanStream({ match: AdminKeys.onlineAllPattern, count: 100 })
    for await (const keys of stream) {
      if (!keys.length) continue
      const pipeline = this.redis.pipeline()
      for (const key of keys) pipeline.get(key)
      const results = await pipeline.exec()
      for (const [err, val] of results) {
        if (err || !val) continue
        try {
          const data: AdminOnlineFields = JSON.parse(val as string)
          if (data && data.userName) allOnline.push(data as unknown as ResMonOnlineDto)
        } catch {}
      }
    }
    const rows = allOnline.filter((item) =>
      item.ipaddr?.includes(ipaddr) && item.userName?.includes(userName),
    )
    return { rows, total: rows.length }
  }

  // 单条强退：只踢指定 session，不影响同用户的其他会话
  async deletOnline(tokenKey: string) {
    const raw = await this.redis.get(tokenKey)
    if (!raw) return

    try {
      const data: AdminOnlineFields = JSON.parse(raw)
      if (data.jwtToken) {
        const parts = tokenKey.replace(`${AdminKeyPrefix.online}:`, '').split(':')
        const userId = parts[0]
        // 从单会话 token key 移除（仅匹配时）
        const singleToken = await this.redis.get(AdminKeys.token(userId))
        if (singleToken === data.jwtToken) {
          await this.redis.del(AdminKeys.token(userId))
        }
        // 从多会话 Set 移除该条 token
        await this.redis.srem(AdminKeys.tokens(userId), data.jwtToken)
      }
    } catch {}

    // 只删除这条 online key
    await this.redis.del(tokenKey)
  }
}
