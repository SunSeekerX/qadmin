import { Injectable, Logger } from '@nestjs/common'
import { HttpsProxyAgent } from 'https-proxy-agent'
import { SocksProxyAgent } from 'socks-proxy-agent'
import { ProxyAgent as UndiciProxyAgent, Agent as UndiciAgent, buildConnector } from 'undici'
import { SocksClient } from 'socks'
import * as https from 'https'

import * as proxyPool from './shared'
import * as proxyPoolCore from './proxy_pool_core'
import { TlsFingerprintService } from './tls_fingerprint.service'

// 代理池 HTTP/SOCKS Agent 与 Undici Dispatcher 缓存管理（按配置哈希自动失效与销毁）
@Injectable()
export class ProxyAgentCacheService {
  private readonly logger = new Logger(ProxyAgentCacheService.name)
  private agentCache = new Map<string, { agent: HttpsProxyAgent<string> | SocksProxyAgent | https.Agent; configHash: string }>()
  private undiciDispatcherCache = new Map<string, { dispatcher: UndiciProxyAgent | UndiciAgent; configHash: string }>()

  constructor(private readonly tlsFingerprintService: TlsFingerprintService) {}

  getProxyAgent(proxyUrl: string, cacheKey: string, config: Required<proxyPool.TransportConfig>): HttpsProxyAgent<string> | SocksProxyAgent | https.Agent {
    const configHash = proxyPoolCore.computeTransportConfigHash(config)
    const cached = this.agentCache.get(cacheKey)
    if (cached && cached.configHash === configHash) return cached.agent

    if (cached) cached.agent.destroy()
    const fpOpts = this.tlsFingerprintService.toTlsConnectOptions(config.tlsFingerprintProfileId)
    const normalizedUrl = proxyPool.normalizeProxyUrl(proxyUrl)
    const hasFp = Object.keys(fpOpts).length > 0
    const isSocks = normalizedUrl.startsWith('socks')
    let agent: HttpsProxyAgent<string> | SocksProxyAgent | https.Agent
    if (isSocks) {
      const isTls = proxyPool.isSocksTlsUrl(normalizedUrl)
      agent = hasFp
        ? proxyPool.createSocksTlsFpAgent(normalizedUrl, fpOpts, config.socksTlsVerify)
        : isTls ? proxyPool.createSocksTlsAgent(normalizedUrl, fpOpts, config.socksTlsVerify) : new SocksProxyAgent(normalizedUrl, { timeout: config.socksTimeout })
    } else {
      agent = hasFp
        ? proxyPool.createHttpProxyTlsFpAgent(normalizedUrl, fpOpts)
        : new HttpsProxyAgent(normalizedUrl, { keepAlive: config.tcpKeepAlive, timeout: config.headersTimeout })
    }
    this.agentCache.set(cacheKey, { agent, configHash })
    return agent
  }

  getUndiciDispatcher(proxyUrl: string, cacheKey: string, config: Required<proxyPool.TransportConfig>): UndiciProxyAgent | UndiciAgent {
    const configHash = proxyPoolCore.computeTransportConfigHash(config)
    const cached = this.undiciDispatcherCache.get(cacheKey)
    if (cached && cached.configHash === configHash) return cached.dispatcher

    if (cached) this.closeUndiciDispatcher(cached.dispatcher)

    const normalizedUrl = proxyPool.normalizeProxyUrl(proxyUrl)
    const isSocks = normalizedUrl.startsWith('socks')
    const dispatcher = isSocks
      ? this.createSocksDispatcher(normalizedUrl, config)
      : this.createHttpProxyDispatcher(proxyUrl, config)

    this.undiciDispatcherCache.set(cacheKey, { dispatcher, configHash })
    return dispatcher
  }

  invalidateProxyAgents(proxyId: number): void {
    const pid = String(proxyId)
    for (const [key, entry] of this.undiciDispatcherCache) {
      const [pidStr] = key.split(':')
      if (pidStr === pid) {
        this.closeUndiciDispatcher(entry.dispatcher)
        this.undiciDispatcherCache.delete(key)
      }
    }
    for (const [key, entry] of this.agentCache) {
      const [pidStr] = key.split(':')
      if (pidStr === pid) {
        entry.agent.destroy()
        this.agentCache.delete(key)
      }
    }
  }

  invalidateGroupAgents(groupId: number): void {
    const suffix = `:${groupId}`
    for (const [key, entry] of this.undiciDispatcherCache) {
      if (key.endsWith(suffix)) {
        this.closeUndiciDispatcher(entry.dispatcher)
        this.undiciDispatcherCache.delete(key)
      }
    }
    for (const [key, entry] of this.agentCache) {
      if (key.endsWith(suffix)) {
        entry.agent.destroy()
        this.agentCache.delete(key)
      }
    }
  }

  invalidateAllAgents(): void {
    for (const entry of this.undiciDispatcherCache.values()) this.closeUndiciDispatcher(entry.dispatcher)
    this.undiciDispatcherCache.clear()
    for (const entry of this.agentCache.values()) entry.agent.destroy()
    this.agentCache.clear()
  }

  get size(): number {
    return this.agentCache.size
  }

  private closeUndiciDispatcher(dispatcher: UndiciProxyAgent | UndiciAgent): void {
    const closable = dispatcher as (UndiciProxyAgent | UndiciAgent) & { close?: () => Promise<unknown>; destroy?: () => void }
    if (typeof closable.close === 'function') {
      closable.close().catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
      return
    }
    if (typeof closable.destroy === 'function') {
      try { closable.destroy() } catch (e) { this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)) }
    }
  }

  private createSocksDispatcher(proxyUrl: string, config: Required<proxyPool.TransportConfig>): UndiciAgent {
    const parsed = new URL(proxyUrl)
    const useTls = parsed.protocol === 'socks5+tls:'
    const proxyType: 4 | 5 = 5 // socks4 已移除，仅 socks5 家族
    const proxyHost = parsed.hostname
    const proxyPort = Number(parsed.port)
    if (!proxyPort) throw new Error(`SOCKS 代理 URL 缺少端口: ${proxyUrl}`)
    const userId = decodeURIComponent(parsed.username)
    const password = decodeURIComponent(parsed.password)
    const fpOpts = this.tlsFingerprintService.toTlsConnectOptions(config.tlsFingerprintProfileId)
    const upstreamConnector = buildConnector({
      maxCachedSessions: config.maxCachedSessions,
      allowH2: config.allowH2,
      ...fpOpts,
    })

    return new UndiciAgent({
      connections: config.connections,
      pipelining: config.pipelining,
      keepAliveTimeout: config.keepAliveTimeout,
      keepAliveMaxTimeout: config.keepAliveMaxTimeout,
      headersTimeout: config.headersTimeout,
      bodyTimeout: config.bodyTimeout,
      allowH2: config.allowH2,
      connect: async (opts, cb) => {
        try {
          const targetHost = opts.hostname
          const targetPort = opts.port ? Number(opts.port) : (opts.protocol === 'https:' ? 443 : 80)
          const destination = { host: targetHost, port: targetPort }
          const socket = useTls
            ? await proxyPool.connectSocksThroughTls(parsed, destination, { timeout: config.socksTimeout, rejectUnauthorized: config.socksTlsVerify ?? false })
            : (await SocksClient.createConnection({
                proxy: { host: proxyHost, port: proxyPort, type: proxyType, userId: userId || undefined, password: password || undefined },
                command: 'connect',
                destination,
                timeout: config.socksTimeout,
              })).socket
          socket.setNoDelay(config.tcpNoDelay)
          if (config.tcpKeepAlive) socket.setKeepAlive(true, config.tcpKeepAliveInitialDelay)
          if (opts.protocol === 'https:') {
            upstreamConnector({ ...opts, httpSocket: socket }, cb)
          } else {
            cb(null, socket)
          }
        } catch (err) {
          this.logger.warn(err instanceof Error ? (err.stack || err.message) : String(err))
          cb(err, null)
        }
      },
    })
  }

  private createHttpProxyDispatcher(proxyUrl: string, config: Required<proxyPool.TransportConfig>): UndiciProxyAgent {
    const fpOpts = this.tlsFingerprintService.toTlsConnectOptions(config.tlsFingerprintProfileId)
    const tlsOpts: Parameters<typeof buildConnector>[0] = {
      maxCachedSessions: config.maxCachedSessions,
      allowH2: config.allowH2,
      keepAlive: config.tcpKeepAlive,
      keepAliveInitialDelay: config.tcpKeepAlive ? config.tcpKeepAliveInitialDelay : undefined,
      ...fpOpts,
    }
    return new UndiciProxyAgent({
      uri: proxyUrl,
      connections: config.connections,
      pipelining: config.pipelining,
      keepAliveTimeout: config.keepAliveTimeout,
      keepAliveMaxTimeout: config.keepAliveMaxTimeout,
      headersTimeout: config.headersTimeout,
      bodyTimeout: config.bodyTimeout,
      allowH2: config.allowH2,
      requestTls: tlsOpts,
      proxyTls: tlsOpts,
    })
  }
}
