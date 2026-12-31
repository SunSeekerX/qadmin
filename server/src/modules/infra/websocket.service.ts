import { Injectable, Logger, OnApplicationShutdown } from '@nestjs/common'
import { JwtService } from '@nestjs/jwt'
import type { WebSocketServer, WebSocket } from 'ws'
import { Server as HttpServer, IncomingMessage } from 'http'

import { appEvents } from 'src/common/app_events'
import { env } from 'src/common/env'
import { AuthService } from '../system/sys_auth.service'
import { TenantService } from '../system/sys_tenant.service'
import { Payload } from '../login/login.interface'

// 原生 WebSocket 推送，仅依赖 ws；握手时用 JWT 认证，维护 userId -> 连接集合做定向推送
// 由 main.ts 启动后用 HTTP server 初始化
// 局限：userSockets 为单实例内存态，多实例定向推送需自行接 Redis 广播
@Injectable()
export class WebsocketService implements OnApplicationShutdown {
  private wss: WebSocketServer | null = null
  private readonly userSockets = new Map<number, Set<WebSocket>>()
  private readonly socketTokens = new WeakMap<WebSocket, string>()
  private readonly logger = new Logger(WebsocketService.name)
  private readonly onNotify = ({ userId, content }: { userId: number; content: string }) => {
    this.sendToUser(userId, 'notify', { content }).catch(e => this.logger.error(e instanceof Error ? (e.stack || e.message) : String(e)))
  }

  constructor(
    private readonly jwtService: JwtService,
    private readonly authService: AuthService,
    private readonly tenantService: TenantService,
  ) {}

  async init(server: HttpServer) {
    if (this.wss) return
    const { WebSocketServer } = await import('ws')
    this.wss = new WebSocketServer({ server, path: '/ws' })
    this.wss.on('connection', (socket, request) => {
      this.onConnection(socket, request).catch(e => this.logger.error(e instanceof Error ? (e.stack || e.message) : String(e)))
    })
    // 订阅业务事件 → 推送给目标用户（站内信等；未启用 WS 时本订阅不存在，emit 为 no-op）
    appEvents.on('notify', this.onNotify)
  }

  private async authenticate(token: string): Promise<Payload> {
    const payload = this.jwtService.verify<Payload>(token)
    if (env.tenantEnable) await this.tenantService.validTenant(payload.tenantId)
    await this.authService.validateToken(payload, token)
    return payload
  }

  private async onConnection(socket: WebSocket, request: IncomingMessage) {
    try {
      const token = this.extractToken(request)
      if (!token) {
        socket.close()
        return
      }
      const payload = await this.authenticate(token)
      if (socket.readyState !== 1) return
      const userId = payload.userId
      this.socketTokens.set(socket, token)
      if (!this.userSockets.has(userId)) this.userSockets.set(userId, new Set())
      this.userSockets.get(userId).add(socket)
      // 仅在对端确实响应心跳时续期，断网或已撤销的设备不再延长。
      const interval = payload.idle ? Math.max(15, Math.min(900, Math.floor(payload.idle / 3))) : 900
      let awaitingPong = false
      const heartbeat = setInterval(() => {
        if (socket.readyState !== 1) return
        if (awaitingPong) return socket.terminate()
        awaitingPong = true
        socket.ping()
      }, interval * 1000)
      socket.on('pong', () => {
        if (!awaitingPong) return
        awaitingPong = false
        this.authenticate(token).catch(() => socket.close(1008, 'Session expired'))
      })
      socket.on('close', () => {
        clearInterval(heartbeat)
        const set = this.userSockets.get(userId)
        if (set) {
          set.delete(socket)
          if (!set.size) this.userSockets.delete(userId)
        }
      })
    } catch (e) {
      this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
      socket.close(1008, 'Session expired')
    }
  }

  // token 取自连接 URL 的 query（ws://host/ws?token=xxx），兼容从 sec-websocket-protocol 头传
  private extractToken(request: IncomingMessage): string | null {
    const url = new URL(request.url || '', 'http://localhost')
    const fromQuery = url.searchParams.get('token')
    if (fromQuery) return fromQuery
    const proto = request.headers['sec-websocket-protocol']
    return typeof proto === 'string' ? proto : null
  }

  /* 推送给指定用户的所有连接 */
  async sendToUser(userId: number, event: string, data: any): Promise<void> {
    const set = this.userSockets.get(userId)
    if (!set) return
    const payload = JSON.stringify({ event, data })
    await Promise.all([...set].map(socket => this.sendAuthenticated(socket, payload)))
  }

  /* 广播给所有连接 */
  async broadcast(event: string, data: any): Promise<void> {
    if (!this.wss) return
    const payload = JSON.stringify({ event, data })
    await Promise.all([...this.wss.clients].map(socket => this.sendAuthenticated(socket, payload)))
  }

  private async sendAuthenticated(socket: WebSocket, payload: string): Promise<void> {
    if (socket.readyState !== 1) return
    const token = this.socketTokens.get(socket)
    if (!token) return
    try {
      // 每次推送重验：已经建立的连接也必须遵守退出登录、强退、禁用和令牌过期。
      await this.authenticate(token)
      if (socket.readyState === 1) socket.send(payload)
    } catch (e) {
      this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
      socket.close(1008, 'Session expired')
    }
  }

  async onApplicationShutdown(): Promise<void> {
    appEvents.off('notify', this.onNotify)
    if (!this.wss) return
    for (const socket of this.wss.clients) socket.terminate()
    await new Promise<void>(resolve => this.wss.close(() => resolve()))
    this.userSockets.clear()
    this.wss = null
  }

  /* 当前在线用户数 */
  onlineUserCount(): number {
    return this.userSockets.size
  }
}
