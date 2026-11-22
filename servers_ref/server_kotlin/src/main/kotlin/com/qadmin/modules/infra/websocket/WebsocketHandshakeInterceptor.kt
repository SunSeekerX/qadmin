package com.qadmin.modules.infra.websocket

import com.qadmin.security.AuthValidator
import org.slf4j.LoggerFactory
import org.springframework.http.server.ServerHttpRequest
import org.springframework.http.server.ServerHttpResponse
import org.springframework.stereotype.Component
import org.springframework.web.socket.WebSocketHandler
import org.springframework.web.socket.server.HandshakeInterceptor
import org.springframework.web.util.UriComponentsBuilder

// WebSocket 握手复用 HTTP 的状态化鉴权，将凭据留给每次推送前复核。
@Component
class WebsocketHandshakeInterceptor(private val authValidator: AuthValidator) : HandshakeInterceptor {

    private val log = LoggerFactory.getLogger(javaClass)

    override fun beforeHandshake(
        request: ServerHttpRequest,
        response: ServerHttpResponse,
        wsHandler: WebSocketHandler,
        attributes: MutableMap<String, Any>,
    ): Boolean {
        val token = UriComponentsBuilder.fromUri(request.uri).build().queryParams.getFirst("token")
            ?: request.headers.getFirst("Sec-WebSocket-Protocol")
        if (token.isNullOrBlank()) return false
        return try {
            val user = authValidator.validate(token)
            attributes[ATTR_USER_ID] = user.userId
            attributes[ATTR_TOKEN] = token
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
        const val ATTR_TOKEN = "sessionToken"
    }
}
