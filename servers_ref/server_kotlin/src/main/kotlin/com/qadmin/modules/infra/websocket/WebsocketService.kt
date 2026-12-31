package com.qadmin.modules.infra.websocket

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.security.AuthValidator
import com.qadmin.modules.system.i18n.BizErrors
import org.slf4j.LoggerFactory
import org.springframework.scheduling.annotation.Scheduled
import org.springframework.stereotype.Service
import org.springframework.web.socket.CloseStatus
import org.springframework.web.socket.TextMessage
import org.springframework.web.socket.WebSocketSession
import org.springframework.web.socket.handler.TextWebSocketHandler
import java.util.concurrent.ConcurrentHashMap

// 原生 WebSocket 推送（对标 NestJS WebsocketService）：维护 userId -> session 集合做定向推送 + 全量广播。
// 握手鉴权在 WebsocketHandshakeInterceptor 完成（userId 已放进 session attributes）。
// 局限：userSockets 为单实例内存态，多实例定向推送需自行接 Redis 广播（与 NestJS 同等局限）。
@Service
class WebsocketService(private val objectMapper: ObjectMapper, private val authValidator: AuthValidator) : TextWebSocketHandler() {

    private val log = LoggerFactory.getLogger(javaClass)

    // userId -> 该用户的所有活跃连接（一个用户可多端登录）
    private val userSockets = ConcurrentHashMap<Int, MutableSet<WebSocketSession>>()

    // 连接建立：从 session attributes 取握手期校验出的 userId，登记到 userSockets
    override fun afterConnectionEstablished(session: WebSocketSession) {
        val userId = session.attributes[WebsocketHandshakeInterceptor.ATTR_USER_ID] as? Int
        if (userId == null) {
            session.close(CloseStatus.POLICY_VIOLATION)
            return
        }
        userSockets.computeIfAbsent(userId) { ConcurrentHashMap.newKeySet() }.add(session)
    }

    // 连接关闭：从 userSockets 摘除该 session，空集合则移除该 userId
    override fun afterConnectionClosed(session: WebSocketSession, status: CloseStatus) {
        val userId = session.attributes[WebsocketHandshakeInterceptor.ATTR_USER_ID] as? Int ?: return
        val set = userSockets[userId] ?: return
        set.remove(session)
        if (set.isEmpty()) userSockets.remove(userId, set)
    }

    // 推送给指定用户的所有连接（对齐前端 { event, data } 格式）
    fun sendToUser(userId: Int, event: String, data: Any?) {
        val set = userSockets[userId] ?: return
        val payload = TextMessage(serialize(event, data))
        for (session in set) trySend(session, payload)
    }

    // 广播给所有连接
    fun broadcast(event: String, data: Any?) {
        if (userSockets.isEmpty()) return
        val payload = TextMessage(serialize(event, data))
        for (set in userSockets.values) for (session in set) trySend(session, payload)
    }

    // 当前在线用户数（去重后的 userId 数）
    fun onlineUserCount(): Int = userSockets.size

    @Scheduled(fixedDelay = 15_000)
    fun keepAlive() {
        val now = System.currentTimeMillis()
        for (set in userSockets.values) for (session in set) {
            val next = session.attributes["nextSessionCheck"] as? Long ?: 0L
            if (now >= next) trySend(session, null)
        }
    }

    private fun trySend(session: WebSocketSession, message: TextMessage?) {
        if (!session.isOpen) return
        try {
            synchronized(session) {
                if (!session.isOpen) return
                val token = session.attributes[WebsocketHandshakeInterceptor.ATTR_TOKEN] as? String
                    ?: throw BizErrors.bizError("SESSION_EXPIRED")
                val user = authValidator.validate(token)
                val period = (user.idleSeconds / 3).coerceIn(15, 900) * 1000
                session.attributes["nextSessionCheck"] = minOf(user.idleExpireAt, System.currentTimeMillis() + period)
                if (session.isOpen && message != null) session.sendMessage(message)
            }
        } catch (e: Exception) {
            log.warn("send failed", e)
            try { session.close(CloseStatus.POLICY_VIOLATION) }
            catch (closeError: Exception) { log.warn("close failed", closeError) }
        }
    }

    private fun serialize(event: String, data: Any?): String =
        objectMapper.writeValueAsString(mapOf("event" to event, "data" to data))
}
