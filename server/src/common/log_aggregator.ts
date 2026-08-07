// 通用告警折叠器：同一 sig 在窗口内只输出首条，其余只累加计数，窗口结束由后台 tick 输出一行汇总。
// 全局规则「告警必须自带聚合上限」的落地——一条周期性误报就能把 err.log 刷到几十万行
// （llysc 生产实测 4.5h 单条同款 warn 22737 条、占全部 warn 28%），真实错误从此看不见。
// 本项目的高危场景：多后端共库同抢 cron 锁，抢不到锁/代理不可用这类周期性 warn 会按后端数放大。
// 自 llysc server/src/common/log_aggregator.ts 同步，语义/窗口/tick/桶上限/汇总行格式保持一致。
import { Logger } from '@nestjs/common'

const LOG_AGG_WINDOW_MS = 60_000 // 折叠窗口 60s
const LOG_AGG_TICK_MS = 30_000 // 后台扫描间隔 30s
const LOG_AGG_MAX_BUCKETS = 512 // 桶数硬上限；sig 必须掩掉易变段以保证桶数有界

const _aggLogger = new Logger('LogAgg')
const _aggBuckets = new Map<string, { windowStart: number; count: number }>()

// count<=1 的窗口首条已原样输出过，不再补汇总
const flushAggBucket = (sig: string, count: number): void => {
  if (count > 1) _aggLogger.warn(`[LogAgg] sig=${sig} window=60s count=${count}`)
}

// 窗口结束即清桶（同步逻辑无异步调用，不存在 unhandled rejection）
const _aggTimer = setInterval(() => {
  const now = Date.now()
  for (const [sig, bucket] of _aggBuckets) {
    if (now - bucket.windowStart < LOG_AGG_WINDOW_MS) continue
    flushAggBucket(sig, bucket.count)
    _aggBuckets.delete(sig)
  }
}, LOG_AGG_TICK_MS)
_aggTimer.unref()

// sig 必须掩掉易变段（用户 id、时间戳、随机 token 等）以保证桶数有界；
// 形如 `proxy-unavailable:${host}` 而非 `proxy-unavailable:${requestId}`
export const aggWarn = (sig: string, message: string): void => {
  const now = Date.now()
  const bucket = _aggBuckets.get(sig)
  if (bucket) {
    if (now - bucket.windowStart < LOG_AGG_WINDOW_MS) {
      bucket.count++
      return
    }
    // 窗口已过但 tick 还没扫到：先补上一窗汇总再开新窗，累计数不丢
    flushAggBucket(sig, bucket.count)
    bucket.windowStart = now
    bucket.count = 1
    _aggLogger.warn(message)
    return
  }
  // 桶数到上限不再建桶，新 sig 原样透传输出（绝不静默丢弃）
  if (_aggBuckets.size >= LOG_AGG_MAX_BUCKETS) {
    _aggLogger.warn(message)
    return
  }
  _aggBuckets.set(sig, { windowStart: now, count: 1 })
  _aggLogger.warn(message)
}
