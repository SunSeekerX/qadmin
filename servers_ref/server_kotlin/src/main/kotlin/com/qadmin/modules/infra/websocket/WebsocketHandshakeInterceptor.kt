package com.qadmin.modules.infra.websocket

import com.qadmin.security.JwtService
import org.slf4j.LoggerFactory
import org.springframework.http.server.ServerHttpRequest
import org.springframework.http.server.ServerHttpResponse
import org.springframework.stereotype.Component
import org.springframework.web.socket.WebSocketHandler
import org.springframework.web.socket.server.HandshakeInterceptor
import org.springframework.web.util.UriComponentsBuilder

// WebSocket 握手拦截器（对标 NestJS WebsocketService.extractToken + jwtService.verify）。
// 从握手 URL 的 token query 参数取 JWT 校验，把 userId 放入 session attributes 供 handler 读取。
// 仅做无状态签名校验（对齐 NestJS 握手期 jwtService.verify），不查 Redis token 态；校验失败拒绝握手。
@Component
class WebsocketHandshakeInterceptor(private val jwtService: JwtService) : HandshakeInterceptor {

    private val log = LoggerFactory.getLogger(javaClass)

    override fun beforeHandshake(
        request: ServerHttpRequest,
        response: ServerHttpResponse,
        wsHandler: WebSocketHandler,
        attributes: MutableMap<String, Any>,
    ): Boolean {
        val token = UriComponentsBuilder.fromUri(request.uri).build().queryParams.getFirst("token")
        if (token.isNullOrBlank()) return false
        return try {
            val userId = jwtService.verify(token).getClaim("userId").asInt() ?: return false
            attributes[ATTR_USER_ID] = userId
            true
        } catch (e: Exception) {
            log.warn("handshake reject", e)
            false
        }
    }

    override fun afterHandshake(
        request: ServerHttpRequest,
        response: ServerHttpResponse,
        wsHandler: WebSocketHandler,
        exception: Exception?,
    ) {
    }

    companion object {
        const val ATTR_USER_ID = "userId"
    }
}
