import { Injectable, Logger } from '@nestjs/common'
import { InjectRedis } from '@nestjs-modules/ioredis'
import Redis from 'ioredis'
import { randomBytes } from 'crypto'

import { LUA_LOCK_RENEW, LUA_LOCK_RELEASE } from './lua_scripts'

const LOCK_SCRIPTS: Record<string, string> = {
  renew: LUA_LOCK_RENEW,
  release: LUA_LOCK_RELEASE,
}

@Injectable()
export class DistributedLockService {
  private readonly logger = new Logger(DistributedLockService.name)
  private sha: Record<string, string> = {}

  constructor(@InjectRedis() private readonly redis: Redis) {}

  async onModuleInit() {
    // 预加载失败不阻断启动：evalsha 侧有 NOSCRIPT 兜底，运行时会按需重新加载
    for (const [name, script] of Object.entries(LOCK_SCRIPTS)) {
      try {
        this.sha[name] = await this.redis.script('LOAD', script) as string
      } catch (e) {
        this.logger.warn(`Lua 脚本预加载失败(运行时按需加载): lock/${name}: ${e instanceof Error ? (e.stack || e.message) : String(e)}`)
      }
    }
  }

  // evalsha + NOSCRIPT 兜底：Redis 重启/FLUSHDB(本项目发布流程即会 FLUSHDB) 会清空脚本缓存，
  // 裸 evalsha 此时直接抛 NOSCRIPT——续租与释放双双失效。回退 EVAL 保证本次成功，并异步重载 SHA
  private async evalsha(name: string, numKeys: number, ...args: (string | number)[]): Promise<any> {
    const script = LOCK_SCRIPTS[name]
    const cached = this.sha[name]
    if (cached) {
      try {
        return await this.redis.evalsha(cached, numKeys, ...args)
      } catch (e: any) {
        if (!e.message?.includes('NOSCRIPT')) throw e
        this.logger.warn(`NOSCRIPT fallback → EVAL: lock/${name}`)
      }
    }
    const result = await this.redis.eval(script, numKeys, ...args)
    this.redis.script('LOAD', script).then(newSha => { this.sha[name] = newSha as string }).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    return result
  }

  // 生成 16 字节随机 owner token
  private generateToken = () => randomBytes(16).toString('hex')

  // 尝试获取锁，返回 owner token 或 null
  async tryAcquire(lockKey: string, ttlMs: number): Promise<string | null> {
    const token = this.generateToken()
    const result = await this.redis.set(lockKey, token, 'PX', ttlMs, 'NX')
    return result === 'OK' ? token : null
  }

  // 限时自旋获取: waitMs 内每 50ms 重试, 拿不到返回 null; 调用方负责 try/finally release
  async acquireWait(lockKey: string, ttlMs: number, waitMs: number): Promise<string | null> {
    const deadline = Date.now() + waitMs
    for (;;) {
      const token = await this.tryAcquire(lockKey, ttlMs)
      if (token) return token
      if (Date.now() >= deadline) return null
      await new Promise(resolve => setTimeout(resolve, 50))
    }
  }

  // 续租: compare-and-pexpire
  async renew(lockKey: string, token: string, ttlMs: number): Promise<boolean> {
    const result = await this.evalsha('renew', 1, lockKey, token, String(ttlMs))
    return result === 1
  }

  // 释放: compare-and-del
  async release(lockKey: string, token: string): Promise<boolean> {
    const result = await this.evalsha('release', 1, lockKey, token)
    return result === 1
  }

  // 高级 API: 获取锁 -> 续租 -> 执行 -> 释放
  // TTL/3 周期续租，防止长任务锁过期被其他 worker 重入
  //
  // [人工决策-2026-08-05 10:52:31] 续租失败必须分两类处置，且要把结论交给回调（对齐通用规则「有租约的占用
  // 必须周期续租；瞬态失败重试不终止，Lua 明确返 0 才不可恢复」）。自 llysc 同步：
  //   ① Redis 抛错/不可达 = 瞬态：绝不据此停止续租，靠下一轮重试。旧实现 catch 成 false 后直接 clearInterval，
  //      一次网络抖动就永久停续租，长任务后半程裸奔在过期锁上。
  //   ② Lua 明确返 0 = 锁已不属于我们（被过期清理/人为删/FLUSHDB）：无法恢复，置 lost 标记并停续租。
  // 回调可选接第一个参数 { isHeld() } 自查——有外部副作用的路径应在每次副作用前查一次；
  // 本项目多后端共库抢同一把 cron 锁，锁没了还继续执行就是跨端重复执行。不接参数的既有调用零行为变化。
  async withLock<T>(lockKey: string, fn: (lock?: { isHeld: () => boolean }) => Promise<T>, ttlMs = 30_000): Promise<T | null> {
    const token = await this.tryAcquire(lockKey, ttlMs)
    if (!token) return null

    let lost = false
    const renewInterval = Math.max(Math.floor(ttlMs / 3), 1000)
    const timer = setInterval(() => {
      this.renew(lockKey, token, ttlMs).then(renewed => {
        if (renewed) return
        // 明确返 0：锁已不是我们的，续下去也没意义
        lost = true
        clearInterval(timer)
        this.logger.warn(`锁已丢失（续租返回 0，可能被过期清理或人为删除）: ${lockKey}`)
      }).catch(e => {
        // 瞬态：只记日志，保留定时器等下一轮（此刻锁在 Redis 里通常仍然有效）
        console.error(e)
        this.logger.warn(`锁续租异常（瞬态，下轮重试）: ${lockKey}: ${e.message}`)
      })
    }, renewInterval)

    try {
      return await fn({ isHeld: () => !lost })
    } finally {
      clearInterval(timer)
      await this.release(lockKey, token).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }
  }
}
