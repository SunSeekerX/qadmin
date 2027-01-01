// 代理池域内纯函数，无 DI 依赖。

import * as os from 'os'
import * as tls from 'tls'
import * as https from 'https'
import * as net from 'net'
import { SocksClient } from 'socks'

// 跨实例唯一分片标识（共享 Redis 场景用于 stats Hash field 与分布式锁 token）
export const SHARD_ID = `${os.hostname()}_${process.env.NODE_APP_INSTANCE ?? '0'}_${process.pid}`

// 脱敏代理 URL（去除凭据）
export const maskProxyUrl = (rawUrl: string): string => {
  try {
    const u = new URL(rawUrl)
    if (u.username) u.username = '***'
    if (u.password) u.password = '***'
    return u.toString()
  } catch {
    return rawUrl
  }
}

// ========== Context Key 校验 ==========

const CONTEXT_KEY_RE = /^[a-z0-9_]{1,30}$/

export const validateContextKey = (key: string): boolean => CONTEXT_KEY_RE.test(key)

// ========== 错误分类 ==========

export const classifyProxyError = (statusCode?: number, error?: any): string => {
  if (statusCode) {
    if (statusCode === 429) return '429'
    if (statusCode >= 500) return '5xx'
    if (statusCode === 408 || statusCode === 504) return 'timeout'
    return 'other'
  }
  if (!error) return 'connect'
  const code = error.code || error.cause?.code || ''
  const msg = (error.message || '').toLowerCase()
  const causeMsg = (error.cause?.message || '').toLowerCase()
  if (code === 'UND_ERR_SOCKET' && causeMsg.includes('goaway')) return 'goaway'
  if (code === 'ETIMEDOUT' || code === 'UND_ERR_CONNECT_TIMEOUT' || code === 'ABORT_ERR' || msg.includes('timeout')) return 'timeout'
  if (code === 'ECONNREFUSED' || code === 'ECONNRESET' || code === 'ENOTFOUND' || msg.includes('connect')) return 'connect'
  return 'other'
}

export const classifyProxyErrorFromStatus = (statusCode?: number): string => {
  if (!statusCode) return 'connect'
  if (statusCode === 429) return '429'
  if (statusCode >= 500) return '5xx'
  if (statusCode === 408 || statusCode === 504) return 'timeout'
  return 'other'
}

// 代理健康只反映传输层：收到任何 HTTP 状态码即代理已把请求送达上游（业务错误 4xx/5xx 归业务侧），传输成功；
// 收不到任何响应（connect 失败/超时/读超时/响应前 reset，statusCode 为空）才是传输失败。
// 熔断/权重/监控统计统一用此判据，避免"调度认为健康、统计认为失败"的分裂。
export const isProxyTransportOk = (success: boolean, statusCode?: number): boolean => success || statusCode != null

// ========== 代理 URL 处理 ==========

// socks4 已移除：Go 不支持 socks4 dial，双端共享 DB 不再接受 socks4 配置 [人工决策-2026-06-08 03:13:58]
const ALLOWED_PROTOCOLS = new Set(['http:', 'https:', 'socks5:', 'socks5h:', 'socks5+tls:'])

export const isSocksTlsUrl = (url: string): boolean => new URL(url).protocol.toLowerCase() === 'socks5+tls:'

export const normalizeProxyUrl = (url: string): string => {
  const parsed = new URL(url)
  const proto = parsed.protocol.toLowerCase()
  if (!ALLOWED_PROTOCOLS.has(proto)) throw new Error(`不支持的代理协议: ${proto}`)
  if (proto === 'socks5:') parsed.protocol = 'socks5h:'
  return parsed.toString()
}

export interface SocksTlsOptions {
  rejectUnauthorized?: boolean
  timeout?: number
}

// 通过 TLS 隧道建立 SOCKS5 连接：先 tls.connect 到代理，再在 TLS socket 上跑 SOCKS5 握手
export const connectSocksThroughTls = (proxy: URL, destination: { host: string; port: number }, opts?: SocksTlsOptions | number): Promise<net.Socket> =>
  new Promise((resolve, reject) => {
    const proxyHost = proxy.hostname
    const proxyPort = Number(proxy.port) || 1080
    const userId = proxy.username ? decodeURIComponent(proxy.username) : undefined
    const password = proxy.password ? decodeURIComponent(proxy.password) : undefined
    const resolved = typeof opts === 'number' ? { timeout: opts, rejectUnauthorized: false } : { rejectUnauthorized: false, ...opts }
    const tlsSocket = tls.connect(proxyPort, proxyHost, { servername: proxyHost, rejectUnauthorized: resolved.rejectUnauthorized ?? false }, () => {
      SocksClient.createConnection({
        existing_socket: tlsSocket,
        proxy: { host: proxyHost, port: proxyPort, type: 5, userId, password },
        command: 'connect',
        destination,
        timeout: resolved.timeout || 30000,
      }).then(({ socket }) => resolve(socket)).catch((err) => { tlsSocket.destroy(); reject(err) })
    })
    tlsSocket.on('error', reject)
  })

// ========== TLS 指纹代理 Agent 工厂 ==========

// 通用 socks5+tls agent：同时兼容 HTTP 和 HTTPS 目标
// HTTPS 目标由 https.request 传入 options.servername，HTTP 目标不会传入
export const createSocksTlsAgent = (proxyUrl: string, fpOpts?: Record<string, any>, socksTlsVerify?: boolean): https.Agent => {
  const proxy = new URL(proxyUrl)
  const agent = new https.Agent()
  const tlsOpts: SocksTlsOptions = { rejectUnauthorized: socksTlsVerify ?? false }
  ;(agent as any).createConnection = (options: any, cb: any) => {
    const destination = { host: options.host, port: Number(options.port) || 443 }
    connectSocksThroughTls(proxy, destination, tlsOpts).then((socket) => {
      if (options.servername) {
        const tlsSocket = tls.connect({ socket, host: options.host, servername: options.servername, ...(fpOpts || {}) })
        cb(null, tlsSocket)
      } else {
        cb(null, socket)
      }
    }).catch(cb)
    return undefined as any
  }
  return agent
}

// HTTPS 专用 socks agent：无条件做上游 TLS（用于已知 HTTPS 目标 + TLS 指纹场景）
export const createSocksTlsFpAgent = (proxyUrl: string, fpOpts: Record<string, any>, socksTlsVerify?: boolean): https.Agent => {
  const agent = new https.Agent()
  const proxy = new URL(proxyUrl)
  const useTls = proxy.protocol === 'socks5+tls:'
  const socksType: 4 | 5 = 5 // socks4 已移除，仅 socks5 家族
  const tlsOpts: SocksTlsOptions = { rejectUnauthorized: socksTlsVerify ?? false }
  ;(agent as any).createConnection = (options: any, cb: any) => {
    const destination = { host: options.host, port: Number(options.port) || 443 }
    const wrapUpstream = (socket: net.Socket) => {
      const tlsSocket = tls.connect({ socket, host: options.host, servername: options.servername || options.host, ...fpOpts })
      cb(null, tlsSocket)
    }
    if (useTls) {
      connectSocksThroughTls(proxy, destination, tlsOpts).then(wrapUpstream).catch(cb)
    } else {
      SocksClient.createConnection({
        proxy: {
          host: proxy.hostname,
          port: Number(proxy.port) || 1080,
          type: socksType,
          userId: proxy.username ? decodeURIComponent(proxy.username) : undefined,
          password: proxy.password ? decodeURIComponent(proxy.password) : undefined,
        },
        command: 'connect',
        destination,
      }).then(({ socket }) => wrapUpstream(socket)).catch(cb)
    }
    return undefined as any
  }
  return agent
}

export const createHttpProxyTlsFpAgent = (proxyUrl: string, fpOpts: Record<string, any>): https.Agent => {
  const agent = new https.Agent()
  const proxy = new URL(proxyUrl)
  const proxyHost = proxy.hostname
  const proxyPort = Number(proxy.port) || (proxy.protocol === 'https:' ? 443 : 80)
  const proxyAuth = proxy.username
    ? `${decodeURIComponent(proxy.username)}:${decodeURIComponent(proxy.password)}`
    : null
  const isHttpsProxy = proxy.protocol === 'https:'

  ;(agent as any).createConnection = (options: any, cb: any) => {
    const targetHost = options.host
    const targetPort = Number(options.port) || 443

    const sendConnect = (socket: net.Socket) => {
      let connectReq = `CONNECT ${targetHost}:${targetPort} HTTP/1.1\r\nHost: ${targetHost}:${targetPort}\r\n`
      if (proxyAuth) connectReq += `Proxy-Authorization: Basic ${Buffer.from(proxyAuth).toString('base64')}\r\n`
      connectReq += '\r\n'
      socket.write(connectReq)
    }

    const socket: net.Socket = isHttpsProxy
      ? tls.connect(proxyPort, proxyHost, { servername: proxyHost }, () => sendConnect(socket))
      : net.connect(proxyPort, proxyHost, () => sendConnect(socket))

    const chunks: Buffer[] = []
    const onData = (chunk: Buffer) => {
      chunks.push(chunk)
      const buf = Buffer.concat(chunks)
      const HEADER_END = Buffer.from('\r\n\r\n')
      const headerEndIdx = buf.indexOf(HEADER_END)
      if (headerEndIdx === -1) return

      socket.removeListener('data', onData)

      const headerStr = buf.slice(0, headerEndIdx).toString()
      const statusLine = headerStr.slice(0, headerStr.indexOf('\r\n'))
      const statusCode = parseInt(statusLine.split(' ')[1], 10)
      if (statusCode !== 200) {
        socket.destroy()
        cb(new Error(`CONNECT 隧道失败: ${statusLine}`), null)
        return
      }

      const remaining = buf.slice(headerEndIdx + HEADER_END.length)
      if (remaining.length > 0) socket.unshift(remaining)

      const tlsSocket = tls.connect({
        socket,
        host: targetHost,
        servername: options.servername || targetHost,
        ...fpOpts,
      })
      cb(null, tlsSocket)
    }

    socket.on('data', onData)
    socket.on('error', (err) => cb(err, null))

    return undefined as any
  }
  return agent
}
