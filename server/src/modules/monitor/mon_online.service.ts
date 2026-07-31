import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable } from '@nestjs/common'

import { PaginatedDto } from 'src/common/base_dto'
import { DateTime } from 'src/common/libs'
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
      // 同批 pipeline 里 GET 记录 + TTL 取会话剩余有效期（写入侧 TTL = SysRedisKeyTTL.ADMIN_ONLINE = env.tokenPeriod，与 JWT exp 同源）
      const pipeline = this.redis.pipeline()
      for (const key of keys) {
        pipeline.get(key)
        pipeline.ttl(key)
      }
      const results = await pipeline.exec()
      for (let i = 0; i < keys.length; i++) {
        const [err, val] = results[2 * i]
        if (err || !val) continue
        try {
          const data: AdminOnlineFields = JSON.parse(val as string)
          if (!data || !data.userName) continue
          const row = data as unknown as ResMonOnlineDto & { jwtToken?: string }
          // jwtToken 是别人会话的活 bearer token（登录时随 online JSON 一起落 Redis 供精确强退用，见 mon_log.service），
          // 原样回吐等于任何持 monitor:online:query 的账号都能拿走他人登录态形成会话劫持。ResMonOnlineDto 只是类型
          // 标注、运行时不裁字段，必须在此显式删除 [人工决策-2026-07-26 19:47:12]
          delete row.jwtToken
          // TTL 负值两种：-1 无过期时间、-2 恰在 GET 与 TTL 之间过期；后者 GET 既已拿到值，按 0 表达"即将失效"
          const [ttlErr, ttlVal] = results[2 * i + 1]
          const ttl = ttlErr ? -1 : (ttlVal as number)
          row.expireSec = ttl === -2 ? 0 : ttl
          // 格式对齐同记录的 loginTime（UTC 裸串，前端 formatDateTime 按 UTC 解析后转业务时区）。
          // 这里显式 DateTime.utc()：mon_log.service 写 loginTime 用的 DateTime.now() 隐含依赖进程 TZ=UTC，不跟进该隐患
          row.expireTime = row.expireSec >= 0 ? DateTime.utc().plus({ seconds: row.expireSec }).toFormat("yyyy-MM-dd'T'HH:mm:ss") : ''
          allOnline.push(row)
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
