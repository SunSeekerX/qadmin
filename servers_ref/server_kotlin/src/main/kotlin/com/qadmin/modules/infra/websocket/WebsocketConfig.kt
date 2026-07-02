package com.qadmin.modules.infra.websocket

import org.springframework.context.annotation.Configuration
import org.springframework.web.socket.config.annotation.EnableWebSocket
import org.springframework.web.socket.config.annotation.WebSocketConfigurer
import org.springframework.web.socket.config.annotation.WebSocketHandlerRegistry

// 注册原生 WebSocket 端点 /ws（裸路径，不带 /api-kotlin 前缀，对齐 NestJS 与前端 libs/websocket.js）。
// 端点通过 WebSocketConfigurer 注册，不走 MVC 的 addPathPrefix，故路径就是 /ws。
// 注意：/ws 握手是普通 HTTP 升级请求，会经过 JwtAuthFilter；该路径无 Authorization 头，需把 /ws 加入
// PublicPaths 放行，否则握手被拦截返回 401。鉴权改由 WebsocketHandshakeInterceptor 用 token query 参数完成。
@Configuration
@EnableWebSocket
class WebsocketConfig(
    private val websocketService: WebsocketService,
    private val handshakeInterceptor: WebsocketHandshakeInterceptor,
) : WebSocketConfigurer {

    override fun registerWebSocketHandlers(registry: WebSocketHandlerRegistry) {
        registry.addHandler(websocketService, "/ws")
            .addInterceptors(handshakeInterceptor)
            .setAllowedOriginPatterns("*")
    }
}
