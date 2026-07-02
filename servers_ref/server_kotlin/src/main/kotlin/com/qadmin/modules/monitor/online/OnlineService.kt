package com.qadmin.modules.monitor.online

import com.fasterxml.jackson.databind.ObjectMapper
import com.fasterxml.jackson.module.kotlin.readValue
import com.qadmin.shared.RedisKeys
import org.slf4j.LoggerFactory
import org.springframework.data.redis.core.ScanOptions
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.stereotype.Service

// 在线用户服务（对齐 NestJS online.service.ts、Go online_service.go）
// 在线记录存于 Redis key RedisKeys.adminOnlineSession(uid, sessionId)，value 为登录时写入的 JSON。
@Service
class OnlineService(
    private val redis: StringRedisTemplate,
    private val mapper: ObjectMapper,
) {
    private val log = LoggerFactory.getLogger(javaClass)

    // 查询在线用户：SCAN 全部 online key，逐个 GET 解析 JSON，按 ipaddr/userName 模糊过滤
    fun list(ipaddr: String, userName: String): Pair<List<Map<String, Any?>>, Long> {
        val keys = scanKeys(RedisKeys.ADMIN_ONLINE_ALL_PATTERN)
        if (keys.isEmpty()) return emptyList<Map<String, Any?>>() to 0L

        val rows = ArrayList<Map<String, Any?>>(keys.size)
        for (key in keys) {
            val raw = redis.opsForValue().get(key) ?: continue
            val data: Map<String, Any?> = try {
                mapper.readValue(raw)
            } catch (e: Exception) {
                log.warn("[Online] 解析在线记录失败 key=$key")
                e.printStackTrace()
                continue
            }
            val name = data["userName"]?.toString() ?: continue
            val ip = data["ipaddr"]?.toString() ?: ""
            if (ipaddr.isNotEmpty() && !ip.contains(ipaddr)) continue
            if (userName.isNotEmpty() && !name.contains(userName)) continue
            rows.add(data)
        }
        return rows to rows.size.toLong()
    }

    // 单条强退：只踢指定 session（取出该 session 的 jwtToken，从 adminTokens 移除，匹配则删 adminToken），再 DEL 该 online key
    fun forceLogout(tokenKey: String) {
        if (!tokenKey.startsWith(RedisKeys.ADMIN_ONLINE_PREFIX)) {
            log.warn("[Online] 强退非法 tokenKey=$tokenKey")
            return
        }
        // key 形如 qadmin:admin:online:<uid>:<sessionId>，倒数第二段是 uid
        val parts = tokenKey.split(":")
        if (parts.size < 5) return
        val uid = parts[parts.size - 2].toIntOrNull()
        if (uid == null) {
            log.warn("[Online] 强退解析 userId 失败 tokenKey=$tokenKey")
            return
        }
        val raw = redis.opsForValue().get(tokenKey)
        if (raw != null) {
            val data: Map<String, Any?>? = try {
                mapper.readValue(raw)
            } catch (e: Exception) {
                log.warn("[Online] 强退解析在线记录失败 tokenKey=$tokenKey")
                e.printStackTrace()
                null
            }
            val jwtToken = data?.get("jwtToken")?.toString()
            if (!jwtToken.isNullOrEmpty()) {
                redis.opsForSet().remove(RedisKeys.adminTokens(uid), jwtToken)
                val stored = redis.opsForValue().get(RedisKeys.adminToken(uid))
                if (stored == jwtToken) redis.delete(RedisKeys.adminToken(uid))
            }
        }
        redis.delete(tokenKey)
    }

    // SCAN 遍历匹配 key（不用 KEYS 命令）
    private fun scanKeys(pattern: String): List<String> {
        val keys = ArrayList<String>()
        val options = ScanOptions.scanOptions().match(pattern).count(200).build()
        redis.scan(options).use { cursor ->
            while (cursor.hasNext()) keys.add(cursor.next())
        }
        return keys
    }
}
