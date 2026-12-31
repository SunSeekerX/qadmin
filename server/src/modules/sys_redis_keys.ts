// Redis Schema Registry — 系统底座
// 所有系统底座 Redis key 在此定义
// key 命名规则：qadmin:{域}:{语义}:{动态参数}，snake_case 段名

import { env } from 'src/common/env'

// Cross-runtime frontend telemetry state. Dirty hours/revision are retained until committed.
export const FrontendObservabilityKeys = {
  dirty: 'qadmin:monitor:frontend:dirty', revision: 'qadmin:monitor:frontend:revision',
  lease: 'qadmin:monitor:frontend:lease', alertRound: 'qadmin:monitor:frontend:alert_round',
  cleanupRound: 'qadmin:monitor:frontend:cleanup_round', retry: 'qadmin:monitor:frontend:retry',
  rollupErrors: 'qadmin:monitor:frontend:rollup_errors', alertStates: 'qadmin:monitor:frontend:alert_states',
} as const
export const FrontendObservabilityRedisKeyTTL = { LEASE: 60, ALERT_ROUND: 86400, CLEANUP_ROUND: 172800, ROLLUP_ERRORS: 31 * 86400 } as const
export const FrontendObservabilityRedisKeyLimits = { DIRTY_HOURS: 1024, GROUPS_PER_HOUR: 10000, ALERT_STATES: 10000 } as const

// ========== Hash Field 类型定义 ==========

// qadmin:admin:online:{userId} — Logininfor 实体 + deptName + tokenId
// qadmin:admin:online:{userId}:{sessionId} — session 粒度（多会话支持）
// 值是 JSON.stringify(Object.assign(logininfor, { deptName, tokenId }))
export interface AdminOnlineFields {
  infoId?: number      // 写入 Redis 时尚未入库，PK 不存在
  userName: string
  ipaddr: string
  loginLocation: string
  browser: string
  os: string
  status: string       // '0'=成功 '1'=失败
  msg: string
  loginTime: string    // datetime string
  tokenId: string      // online key 字符串
  deptName: string
  sessionId?: string   // session 标识（UUID 前 12 位）
  jwtToken?: string    // 实际 JWT token（供精确 session 强退时撤销登录态）
}

// ========== 验证码 ==========

// 前缀：缓存监控目录 + builder 共用单一来源
export const CaptchaKeyPrefix = 'qadmin:captcha'

export const CaptchaKeys = {
  // String: 验证码文本
  img: (uuid: string) => `${CaptchaKeyPrefix}:${uuid}`,
} as const

// ========== 管理员 ==========

// 前缀：缓存监控目录 + SCAN/strip + builder 共用单一来源
export const AdminKeyPrefix = {
  token: 'qadmin:admin:token',
  tokens: 'qadmin:admin:tokens',
  sessionToken: 'qadmin:admin:session_token',
  version: 'qadmin:admin:version',
  userinfo: 'qadmin:admin:userinfo',
  name: 'qadmin:admin:name',
  nickName: 'qadmin:admin:nick_name',
  deptId: 'qadmin:admin:dept_id',
  deptName: 'qadmin:admin:dept_name',
  permissions: 'qadmin:admin:permissions',
  roleKeys: 'qadmin:admin:role_keys',
  roles: 'qadmin:admin:roles',
  online: 'qadmin:admin:online',
  loginAttempts: 'qadmin:admin:login_attempts',
  repeat: 'qadmin:admin:repeat',
  throttle: 'qadmin:admin:throttle',
} as const

export const AdminKeys = {
  // String: JWT token
  token: (userId: number | string) => `${AdminKeyPrefix.token}:${userId}`,
  // 独立设备凭据，TTL 按该设备的活跃时间滑动
  sessionToken: (userId: number | string, sid: string) => `${AdminKeyPrefix.sessionToken}:${userId}:${sid}`,
  // 兼容存量多会话 Set
  tokens: (userId: number | string) => `${AdminKeyPrefix.tokens}:${userId}`,
  // String: 版本号（密码变更强制重登）
  version: (userId: number | string) => `${AdminKeyPrefix.version}:${userId}`,
  // String: 用户信息 JSON
  userinfo: (userId: number | string) => `${AdminKeyPrefix.userinfo}:${userId}`,
  // String: 用户名
  name: (userId: number | string) => `${AdminKeyPrefix.name}:${userId}`,
  // String: 昵称
  nickName: (userId: number | string) => `${AdminKeyPrefix.nickName}:${userId}`,
  // String: 部门 ID
  deptId: (userId: number | string) => `${AdminKeyPrefix.deptId}:${userId}`,
  // String: 部门名称
  deptName: (userId: number | string) => `${AdminKeyPrefix.deptName}:${userId}`,
  // String: JSON 数组 — 权限标识列表
  permissions: (userId: number | string) => `${AdminKeyPrefix.permissions}:${userId}`,
  // String: JSON 数组 — 角色标识列表
  roleKeys: (userId: number | string) => `${AdminKeyPrefix.roleKeys}:${userId}`,
  // String: JSON 数组 — 角色对象列表
  roles: (userId: number | string) => `${AdminKeyPrefix.roles}:${userId}`,
  // String: JSON AdminOnlineFields
  online: (userId: number | string) => `${AdminKeyPrefix.online}:${userId}`,
  // String: JSON AdminOnlineFields — session 粒度（多会话支持）
  onlineSession: (userId: number | string, sessionId: string) => `${AdminKeyPrefix.online}:${userId}:${sessionId}`,
  // SCAN 模式：匹配某用户所有 session 粒度 online key
  onlinePattern: (userId: number | string) => `${AdminKeyPrefix.online}:${userId}:*`,
  // SCAN 模式：匹配全部用户 online key（在线列表聚合）
  onlineAllPattern: `${AdminKeyPrefix.online}:*`,
  // String: counter — 登录失败次数
  loginAttempts: (ip: string) => `${AdminKeyPrefix.loginAttempts}:${ip}`,
  // String: JSON — 防重复提交缓存
  repeatSubmit: (url: string) => `${AdminKeyPrefix.repeat}:${url}`,
  // String: counter — 限流计数（per-IP）
  throttle: (ip: string) => `${AdminKeyPrefix.throttle}:${ip}`,
} as const

// ========== 系统配置 ==========

// 前缀：缓存监控目录 + SCAN + builder 共用单一来源
export const SysKeyPrefix = {
  config: 'qadmin:sys:config',
  dict: 'qadmin:sys:dict',
  webConfig: 'qadmin:sys:web_config',
  tableConfig: 'qadmin:sys:table_config',
} as const

export const GoMemoryKeys = {
  configUpdatedChannel: 'qadmin:monitor:go_memory:config_updated',
  configLock: 'qadmin:monitor:go_memory:config_lock',
} as const
export const GoMemoryRedisKeyTTL = { configLock: 30_000 } as const

export const SysKeys = {
  // String: 配置值
  config: (configKey: string) => `${SysKeyPrefix.config}:${configKey}`,
  // SCAN 模式：全部配置缓存 key
  configPattern: `${SysKeyPrefix.config}:*`,
  // String: JSON 数组 — 字典数据
  dict: (dictType: string) => `${SysKeyPrefix.dict}:${dictType.replace(/ +$/, '').toLowerCase()}`,
  // SCAN 模式：全部字典缓存 key
  dictPattern: `${SysKeyPrefix.dict}:*`,
  dictVersion: `${SysKeyPrefix.dict}_version`,
  // String: JSON — Web 用户配置
  webConfig: (userId: number | string) => `${SysKeyPrefix.webConfig}:${userId}`,
  // String: JSON — 表格列配置
  tableConfig: (userId: number | string, tableName: string) => `${SysKeyPrefix.tableConfig}:${userId}:${tableName}`,
  // List: Redis 内存采样快照（资源监控 mon_resource_monitor 写入，最多 MEM_SNAPSHOT_MAX 条）
  redisMemSnapshot: 'qadmin:sys:mem_snapshot',
} as const

// ========== 运行态容量限制 ==========

export const SysRedisKeyLimits = {
  MEM_SNAPSHOT_MAX: 168, // Redis 内存快照最多保留 168 条（每小时一次≈7天）
} as const

// ========== Worker 集群注册表（跨语言协同契约，与 Go/Rust/Python 等后端共享）==========
// 字面量 qadmin: 前缀，跨语言协同契约

export const WorkerKeys = {
  // Hash: field = workerId, value = JSON {lang,pid,hostname,startedAt,lastHeartbeat}
  workers: 'qadmin:workers',
  // String "1" 带 TTL：worker 心跳
  heartbeat: (workerId: string) => `qadmin:worker:${workerId}:heartbeat`,
  // String JSON：worker 快照（process 等类型）
  snapshot: (workerId: string, type: string) => `qadmin:worker:${workerId}:snapshot:${type}`,
} as const

export const WorkerTTL = {
  HEARTBEAT_MS: 30_000, // 心跳 TTL 30s（10s 续期，对齐 Go TTLHeartbeat）
  SNAPSHOT_SEC: 60,     // 快照 TTL 60s（对齐 Go TTLSnapshot）
} as const

// ========== Cron 调度（跨后端契约，与 Go/Rust 逐字一致）==========

export const CronKeys = {
  // String(owner token): mon_job 分钟桶锁 — SET NX PX90s，全后端每分钟仅一个实例执行
  windowLock: (jobId: number, minuteBucket: number) => `qadmin:lock:cron:${jobId}:${minuteBucket}`,
  // String(owner token): mon_job 禁止并发运行锁
  runLock: (jobId: number) => `qadmin:lock:cron:running:${jobId}`,
  // String: 上次 tick 分钟（按语言分桶 :node:，本端 misfire 补偿用，非跨端互斥）
  // [人工决策-2026-06-27 00:27:05] NestJS 语言标签定为 node（对齐 Go=go/Rust=rust 的语言名规律 + mon_job 实际运行值），推翻原死常量的 nestjs 值
  lastTickMinute: (jobId: number) => `qadmin:cron:lastTickMinute:node:${jobId}`,
} as const

// ========== 定时任务 TTL ==========
// 所有 cron 任务锁已统一为 CronTrackerKeys.lock(name)（trackWithLock）；旧 qadmin:lock:job:* 命名空间已废弃

export const JobLockTTL = {
  API_LOG_CLEANUP_MS: 300_000, // 5分钟
} as const

// ========== 性能诊断 CPU 采样跨 worker 指令总线（语言无关，NestJS/Go/Rust 共用）==========

export const DiagProfileKeys = {
  // Pub/Sub 频道：采样指令广播
  cmdChannel: 'qadmin:diag:profile:cmd',
  // String: JSON(采样结果)，目标 worker 采完写入，发起方轮询取回后删除
  result: (requestId: string, workerId: string) => `qadmin:diag:profile:result:${requestId}:${workerId}`,
} as const

export const DiagProfileKeyTTL = {
  RESULT: 120,
} as const

// ========== Cron Tracker 共享状态 ==========

export const CronTrackerKeys = {
  // Hash: field=taskName, value=JSON(LastRun)
  lastRuns: 'qadmin:cron:last_runs',
  // Set: member=taskName（被禁用的任务）
  disabled: 'qadmin:cron:disabled',
  // Hash: field=taskName, value=integer string（连续失败次数）
  failures: 'qadmin:cron:failures',
  // String(owner token): 单个 tracker 任务分布式锁（trackWithLock）
  lock: (name: string) => `qadmin:lock:cron:tracker:${name}`,
} as const

// ========== 配置同步（跨后端契约，与 Go/Rust 逐字一致）==========

export const ConfigSyncKeys = {
  // String: 配置版本号（INCR，跨进程广播用）
  version: 'qadmin:config:version',
  // Pub/Sub channel: 配置变更通知
  refreshChannel: 'qadmin:config:refresh',
} as const

// ========== TTL 配置（秒） ==========

export const SysRedisKeyTTL = {
  CAPTCHA: 300,                    // 5分钟
  ADMIN_TOKEN: env.adminSessionIdlePeriod,
  ADMIN_ONLINE: env.adminSessionIdlePeriod,
  LOGIN_ATTEMPTS: 3600,            // 1小时
  REPEAT_SUBMIT: 5,               // 5秒
  THROTTLE: 60,                    // 60秒
  DICT_CACHE: 86_400,              // 24小时（手动刷新仍可用）
  CONFIG_CACHE: 86_400,            // 24小时（手动刷新仍可用）
}

// ========== 辅助函数 ==========

import Redis from 'ioredis'

export const clearUserOnlineSessions = async (redis: Redis, userId: number | string): Promise<void> => {
  await redis.del(AdminKeys.online(userId), AdminKeys.tokens(userId))
  for (const pattern of [AdminKeys.sessionToken(userId, '*'), AdminKeys.onlinePattern(userId)]) {
    let cursor = '0'
    do {
      const [next, keys] = await redis.scan(cursor, 'MATCH', pattern, 'COUNT', 50)
      cursor = next
      if (keys.length) await redis.del(...keys)
    } while (cursor !== '0')
  }
}

// 单会话退出只删除匹配的凭据，避免延迟到达的退出请求误删下一次登录。
export const revokeAdminSession = async (redis: Redis, userId: number | string, sid: string | undefined, token: string) => {
  const online = sid ? AdminKeys.onlineSession(userId, sid) : AdminKeys.online(userId)
  const keys = [AdminKeys.token(userId), AdminKeys.tokens(userId), online]
  if (sid) keys.push(AdminKeys.sessionToken(userId, sid))
  await redis.eval(`
    local single = redis.call('GET', KEYS[1]) == ARGV[1]
    if single then redis.call('DEL', KEYS[1]) end
    redis.call('SREM', KEYS[2], ARGV[1])
    if KEYS[4] and redis.call('GET', KEYS[4]) == ARGV[1] then redis.call('DEL', KEYS[4]) end
    if KEYS[4] or single then redis.call('DEL', KEYS[3]) end
    return 1
  `, keys.length, ...keys, token)
}

export const adminCacheKeys = (uid: number) => [
  AdminKeys.name(uid), AdminKeys.nickName(uid), AdminKeys.deptId(uid), AdminKeys.deptName(uid),
  AdminKeys.permissions(uid), AdminKeys.roleKeys(uid), AdminKeys.roles(uid),
]

// 多个设备共享权限。新登录和 getInfo 不能缩短存量会话的权限缓存。
export const setAdminCacheLua = `
  local ttl = tonumber(ARGV[1])
  for i = 1, #KEYS do
    redis.call('SET', KEYS[i], ARGV[i+1], 'EX', math.max(ttl, redis.call('TTL', KEYS[i])))
  end
  return 1
`

// 失效某用户全部登录态缓存(token/权限/角色/资料/在线态)并自增版本号，使存量 JWT 在 validateToken 处失效，强制重新登录
// 角色/菜单/数据权限/用户角色变更后调用，防旧权限随会话 TTL 继续生效（对齐 Go ClearAllUserCache / Rust clear_all_user_cache）
export const clearUserSessionCache = async (redis: Redis, userId: number | string): Promise<void> => {
  await redis.del(
    AdminKeys.token(userId),
    AdminKeys.tokens(userId),
    AdminKeys.permissions(userId),
    AdminKeys.roleKeys(userId),
    AdminKeys.roles(userId),
    AdminKeys.deptId(userId),
    AdminKeys.deptName(userId),
    AdminKeys.name(userId),
    AdminKeys.nickName(userId),
  )
  await clearUserOnlineSessions(redis, userId)
  // 版本号存在(用户在线)才自增：incr 使所有旧 pv 的 token 在 validateToken 处失效；离线用户无需处理
  if (await redis.exists(AdminKeys.version(userId))) await redis.incr(AdminKeys.version(userId))
}

// 批量失效（角色/菜单变更通常影响多个用户）
export const clearUserSessionCacheBatch = async (redis: Redis, userIdArr: Array<number | string>): Promise<void> => {
  for (const userId of userIdArr) await clearUserSessionCache(redis, userId)
}

// 写路径回填（write-through，无条件 SET）
export const cacheSet = (redis: Redis, key: string, value: string, ttlSec: number): Promise<unknown> =>
  redis.set(key, value, 'EX', ttlSec)

// 读路径回填（SET NX，防覆盖写路径刚 SET 的新值）
export const cacheNxSet = (redis: Redis, key: string, value: string, ttlSec: number): Promise<unknown> =>
  redis.set(key, value, 'EX', ttlSec, 'NX')

// API observability registry: config reload and acknowledged browser event replay.
export const ObservabilityKeys = { clientThrottle: (ip: string) => `qadmin:observability:client_throttle:${ip}`, clientEvent: (hash: string) => `qadmin:observability:client_event:${hash}` } as const
export const ObservabilityRedisKeyTTL = { CLIENT_EVENT: 8 * 86400 } as const
export const ObservabilityRedisKeyLimits = { BATCH_EVENTS: 20 } as const
export const ApiAccessKeys = { configUpdatedChannel: 'qadmin:monitor:api_access:config_updated' } as const
