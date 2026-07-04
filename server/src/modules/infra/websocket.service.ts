import { Injectable, Logger } from '@nestjs/common'
import { JwtService } from '@nestjs/jwt'
import { WebSocketServer, WebSocket } from 'ws'
import { Server as HttpServer, IncomingMessage } from 'http'

import { appEvents } from 'src/common/app_events'

// 原生 WebSocket 推送，仅依赖 ws；握手时用 JWT 认证，维护 userId -> 连接集合做定向推送
// 由 main.ts 启动后用 HTTP server 初始化
// 局限：userSockets 为单实例内存态，多实例定向推送需自行接 Redis 广播
@Injectable()
export class WebsocketService {
  private wss: WebSocketServer | null = null
  private readonly userSockets = new Map<number, Set<WebSocket>>()
  private readonly logger = new Logger(WebsocketService.name)

  constructor(private readonly jwtService: JwtService) {}

  init(server: HttpServer) {
    if (this.wss) return
    this.wss = new WebSocketServer({ server, path: '/ws' })
    this.wss.on('connection', (socket, request) => this.onConnection(socket, request))
    // 订阅业务事件 → 推送给目标用户（站内信等；未启用 WS 时本订阅不存在，emit 为 no-op）
    appEvents.on('notify', ({ userId, content }) => this.sendToUser(userId, 'notify', { content }))
  }

  private onConnection(socket: WebSocket, request: IncomingMessage) {
    try {
      const token = this.extractToken(request)
      if (!token) {
        socket.close()
        return
      }
      const payload: any = this.jwtService.verify(token)
      const userId = payload.userId
      if (!this.userSockets.has(userId)) this.userSockets.set(userId, new Set())
      this.userSockets.get(userId).add(socket)
      socket.on('close', () => {
        const set = this.userSockets.get(userId)
        if (set) {
          set.delete(socket)
          if (!set.size) this.userSockets.delete(userId)
        }
      })
    } catch (e) {
      this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
      socket.close()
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
  sendToUser(userId: number, event: string, data: any) {
    const set = this.userSockets.get(userId)
    if (!set) return
    const payload = JSON.stringify({ event, data })
    for (const socket of set) if (socket.readyState === WebSocket.OPEN) socket.send(payload)
  }

  /* 广播给所有连接 */
  broadcast(event: string, data: any) {
    if (!this.wss) return
    const payload = JSON.stringify({ event, data })
    for (const socket of this.wss.clients) if (socket.readyState === WebSocket.OPEN) socket.send(payload)
  }

  /* 当前在线用户数 */
  onlineUserCount(): number {
    return this.userSockets.size
  }
}
