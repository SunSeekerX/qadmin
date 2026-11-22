// 代理池域内抽象类（NestJS DI token）。

import type * as proxyPoolTypes from './proxy_pool_types'

export abstract class AbstractProxyPoolService {
  abstract getAvailableProxies(groupId: number | null | undefined, contextKey: string): proxyPoolTypes.ReadonlyProxy[]
  abstract sampleProxy(groupId: number | null | undefined, contextKey: string): Promise<proxyPoolTypes.ReadonlyProxy | null>
  abstract getProxy(proxyId: number, contextKey: string): Promise<proxyPoolTypes.ReadonlyProxy | null>
  abstract recordResult(proxyId: number, contextKey: string, success: boolean, latencyMs: number, statusCode?: number, errorType?: string, successIsTransport?: boolean): void
  abstract releaseProbeOnly(proxyId: number, contextKey: string): void
  abstract renewProbeLock(proxyId: number, contextKey: string): void
  abstract recordProxySwitch(event: Omit<proxyPoolTypes.ProxySwitchLogEntry, 'eventTime' | 'tenantId'>): void
  abstract getProxyConfig(proxyId: number): proxyPoolTypes.ProxyStaticConfig | null
  abstract getEnabledProxyConfigs(): proxyPoolTypes.ProxyStaticConfig[]
  abstract getAllProxyConfigs(): proxyPoolTypes.ProxyStaticConfig[]
  abstract getExpiredProxies(nowMs: number): proxyPoolTypes.ExpiredProxyFallback[]
  abstract countExpiringSoon(nowMs: number): number
  abstract onConfigChanged(cb: () => void): void
  abstract getUndiciDispatcher(proxyUrl: string, proxyId?: number, groupId?: number, channelTlsFpOverride?: number): any
  abstract getProxyAgent(proxyUrl: string, proxyId?: number, groupId?: number): any
  abstract getEffectiveTransportConfig(proxyId?: number, groupId?: number): Required<proxyPoolTypes.TransportConfig>
}

export abstract class AbstractTlsFingerprintService {
  abstract toTlsConnectOptions(profileId?: number): Record<string, any>
}
