// 代理池对外暴露的类型定义（跨域消费者使用）

export interface TransportConfig {
  tcpNoDelay?: boolean
  tcpKeepAlive?: boolean
  tcpKeepAliveInitialDelay?: number
  connections?: number
  pipelining?: number
  allowH2?: boolean
  keepAliveTimeout?: number
  keepAliveMaxTimeout?: number
  headersTimeout?: number
  bodyTimeout?: number
  socksTimeout?: number
  maxCachedSessions?: number
  tlsFingerprintProfileId?: number
  socksTlsVerify?: boolean
}

export interface ProxyStaticConfig {
  id: number
  tenantId: number
  name: string
  url: string
  status: number
  isHealthy: boolean
  baseWeight: number
  tier: number
  groupIds: number[]
  softConcurrencyLimit: number
  hardConcurrencyLimit: number
  transportConfig?: TransportConfig
  // 到期回退（跨域只读消费：upstream 域据此扫描到期代理并回退绑定账号）
  expiresAtMs?: number // 到期时间(epoch ms)，空=永不过期
  fallbackMode: string // none(不动)/direct(直连)/proxy(切备用)
  backupProxyId?: number // fallbackMode=proxy 时切到的备用代理 ID
  expiryWarnDays: number // 到期前预警天数(0=不预警)
}

// 到期代理回退指令（跨域只读：upstream 域据此回退绑定账号）
export interface ExpiredProxyFallback {
  id: number
  fallbackMode: string
  backupProxyId?: number
}

export interface ReadonlyProxy {
  id: number
  url: string
  isHealthy: boolean
  weight: number
  avgLatencyMs: number
  successRate: number
  groupIds: number[]
  tier: number
  softConcurrencyLimit: number
  hardConcurrencyLimit: number
  circuitState: CircuitState
}

export type CircuitState = 'closed' | 'open' | 'half_open'

export interface ProxySwitchLogEntry {
  eventTime: string
  tenantId: number
  proxyIdFrom: number
  proxyIdTo: number
  contextKey: string
  switchSource: string
  channelId: number
  channelKeyId: number
  reason: string
  detail: string
}
