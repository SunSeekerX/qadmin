import Redis from 'ioredis'

import { env } from '@/lib/env'
import { BROWSER_UA } from '@/lib/http_client'

export interface BackendTarget { name: string; baseUrl: string; apiPrefix: string; redisDb: number }

// 从 env 取要对比的后端（至少 2 个才有意义）
// 优先 COMPARE_BACKENDS（泛化：任意 N 个后端 id，配 <ID>_URL/<ID>_PREFIX/<ID>_REDIS_DB）；
// 未配置则回退老约定的 nestjs/go/rust 三端（NESTJS_URL/GO_URL/RUST_URL）。
export const getTargets = (): BackendTarget[] => {
  const ids = env.COMPARE_BACKENDS
  if (ids.length > 0) {
    return ids
      .map((id) => ({ name: id, baseUrl: env.backendUrl(id), apiPrefix: env.backendPrefix(id), redisDb: env.backendRedisDb(id) }))
      .filter((t) => t.baseUrl)
  }
  const targets: BackendTarget[] = []
  if (env.NESTJS_URL) targets.push({ name: 'nestjs', baseUrl: env.NESTJS_URL, apiPrefix: env.NESTJS_API_PREFIX, redisDb: env.REDIS_DB })
  if (env.GO_URL) targets.push({ name: 'go', baseUrl: env.GO_URL, apiPrefix: env.GO_API_PREFIX, redisDb: env.REDIS_DB })
  if (env.RUST_URL) targets.push({ name: 'rust', baseUrl: env.RUST_URL, apiPrefix: env.RUST_API_PREFIX, redisDb: env.REDIS_DB })
  return targets
}

// 各后端登录 admin（隔离模式下各端连自己的库/Redis DB，admin/admin123 通用），带 tenant-id 头
export const loginAdmin = async (target: BackendTarget): Promise<string> => {
  try {
    // 清该后端所在 Redis DB 的 login_attempts（隔离模式各端独立 DB，清全局 DB 命中不到该端残留验证码计数）
    const redis = new Redis({ host: env.REDIS_HOST, port: env.REDIS_PORT, db: target.redisDb, password: env.REDIS_PASSWORD || undefined, maxRetriesPerRequest: 1 })
    redis.on('error', () => {})
    // 后端在容器内时 client IP 是 Docker 网关，用 SCAN 全清 login_attempts:* 而非枚举固定 IP
    let cursor = '0'
    do {
      const [next, keys] = await redis.scan(cursor, 'MATCH', 'qadmin:admin:login_attempts:*', 'COUNT', 100)
      cursor = next
      if (keys.length) await redis.del(...keys).catch(() => {})
    } while (cursor !== '0')
    await redis.quit().catch(() => {})
  } catch {}
  try {
    const res = await fetch(`${target.baseUrl}${target.apiPrefix}/login`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json', 'tenant-id': env.TENANT_ID, 'User-Agent': BROWSER_UA },
      body: JSON.stringify({ username: env.ADMIN_USERNAME, password: env.ADMIN_PASSWORD, code: '', uuid: '' }),
    })
    const data: any = await res.json().catch(() => ({}))
    return data.token || data.data?.token || ''
  } catch {
    return ''
  }
}

// FLUSHALL 会把 worker 注册/心跳/process snapshot/redis-memory snapshot 一并清掉；
// compare 若立刻读取 /monitor/dashboard、/monitor/resource/redis-memory* 等聚合端点，
// 会撞上“运行态恢复中”的时间窗产生伪差异。
//
// 但不同后端的恢复能力并不完全相同：
// - 多数端会回写 process snapshot，Ruby 目前只有 worker 心跳/注册，没有 process snapshot
// - 多数端会冷启动采样 redis-memory，Ruby 目前仅靠 cron 周期采样
//
// 因此 gate 取“跨端共同保证的最小恢复语义”：
// 1. /monitor/worker/metrics 至少能返回 1 个在线 worker
// 2. /monitor/resource/redis-memory 不再报错（返回对象或 null 都可）
//
// 这样能挡住 FLUSHALL 后最早期的半恢复窗口，又不会把已知设计差异（如 Ruby 无 process snapshot）
// 误当成 compare 前置失败。
export const waitForRuntimeReady = async (target: BackendTarget, token: string): Promise<boolean> => {
  const deadline = Date.now() + 45_000
  const sleep = (ms: number) => new Promise((resolve) => setTimeout(resolve, ms))
  while (Date.now() < deadline) {
    try {
      const headers = { 'Content-Type': 'application/json', 'tenant-id': env.TENANT_ID, 'User-Agent': BROWSER_UA, Authorization: `Bearer ${token}` }
      const [workerRes, redisMemRes] = await Promise.all([
        fetch(`${target.baseUrl}${target.apiPrefix}/monitor/worker/metrics`, { headers }),
        fetch(`${target.baseUrl}${target.apiPrefix}/monitor/resource/redis-memory`, { headers }),
      ])
      const workerData: any = await workerRes.json().catch(() => null)
      const workerPayload = workerData?.data ?? workerData
      const workers = Array.isArray(workerPayload?.workers) ? workerPayload.workers : []
      const workerReady = workers.length > 0

      const redisMemData: any = await redisMemRes.json().catch(() => null)
      const redisMemPayload = redisMemData?.data ?? redisMemData
      const redisMemReady = redisMemData != null && (redisMemPayload == null || typeof redisMemPayload === 'object')

      if (workerReady && redisMemReady) return true
    } catch {}
    await sleep(2_000)
  }
  return false
}

// ========== 结构化差异 ==========
// 只比「key 存在性 + 值类型」，不比标量值——跨语言后端的时间格式/数字序列化差异噪音大，
// 而「字段缺失 / 类型不一致（number vs string、object vs array）」才是真正的契约不一致。

export interface FieldDiff {
  path: string
  type: 'type_mismatch' | 'missing' | 'array_empty_mismatch'
  backends: Record<string, string>
}

const typeOf = (v: unknown): string => (v === null ? 'null' : Array.isArray(v) ? 'array' : typeof v)

export const diffStructures = (samples: Record<string, any>): FieldDiff[] => {
  const diffs: FieldDiff[] = []
  const names = Object.keys(samples)
  if (names.length < 2) return diffs

  const walk = (path: string, vals: Record<string, any>) => {
    const types: Record<string, string> = {}
    for (const n of names) types[n] = typeOf(vals[n])
    if (new Set(Object.values(types)).size > 1) {
      diffs.push({ path: path || '(root)', type: 'type_mismatch', backends: types })
      return
    }
    const t = types[names[0]]
    if (t === 'object') {
      const allKeys = new Set<string>()
      for (const n of names) for (const k of Object.keys(vals[n] || {})) allKeys.add(k)
      for (const k of allKeys) {
        const present: Record<string, string> = {}
        let miss = false
        for (const n of names) {
          const has = vals[n] && Object.prototype.hasOwnProperty.call(vals[n], k)
          present[n] = has ? 'present' : 'MISSING'
          if (!has) miss = true
        }
        const childPath = path ? `${path}.${k}` : k
        if (miss) { diffs.push({ path: childPath, type: 'missing', backends: present }); continue }
        walk(childPath, Object.fromEntries(names.map((n) => [n, vals[n][k]])))
      }
    } else if (t === 'array') {
      const lens: Record<string, string> = {}
      let someEmpty = false, someNon = false
      for (const n of names) { const len = (vals[n] || []).length; lens[n] = String(len); if (len === 0) someEmpty = true; else someNon = true }
      if (someEmpty && someNon) diffs.push({ path: `${path}[]`, type: 'array_empty_mismatch', backends: lens })
      if (!someEmpty && someNon) walk(`${path}[0]`, Object.fromEntries(names.map((n) => [n, vals[n][0]])))
    }
    // 标量：忽略值差异
  }
  walk('', samples)
  return diffs
}
