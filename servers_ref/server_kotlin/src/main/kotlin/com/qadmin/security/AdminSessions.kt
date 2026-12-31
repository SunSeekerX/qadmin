package com.qadmin.security

import com.qadmin.shared.RedisKeys
import org.springframework.data.redis.core.ScanOptions
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.data.redis.core.script.DefaultRedisScript

// 登录、HTTP/SSE/WS 鉴权及撤销共用同一组 key。旧 Set 只读，不随新设备续期。
object AdminSessions {
    private fun keys(uid: Int, sid: String?) = listOf(
        RedisKeys.adminToken(uid), RedisKeys.adminSessionToken(uid, sid.orEmpty()),
        RedisKeys.adminTokens(uid), RedisKeys.adminOnlineSession(uid, sid),
    )

    // 返回实际到期时间（毫秒），0 已下线，-1 密码版本变更。
    fun touch(redis: StringRedisTemplate, uid: Int, sid: String?, token: String, pv: Int, idle: Long, maxExpireAt: Long): Long {
        val keys = keys(uid, sid) + RedisKeys.adminVersion(uid) + RedisKeys.adminCacheKeys(uid)
        return redis.execute(TOUCH, keys, token, idle.toString(), maxExpireAt.toString(), pv.toString(), System.currentTimeMillis().toString())
    }

    fun revoke(redis: StringRedisTemplate, uid: Int, sid: String?, token: String) {
        redis.execute(REVOKE, keys(uid, sid), token)
    }

    fun clear(redis: StringRedisTemplate, uid: Int) {
        redis.delete(listOf(RedisKeys.adminToken(uid), RedisKeys.adminTokens(uid), RedisKeys.adminOnlineSession(uid, null)))
        for (pattern in listOf(RedisKeys.adminSessionToken(uid, "*"), RedisKeys.adminOnlinePattern(uid))) {
            val options = ScanOptions.scanOptions().match(pattern).count(50).build()
            redis.scan(options).use { cursor ->
                val keys = mutableListOf<String>()
                while (cursor.hasNext()) keys.add(cursor.next())
                if (keys.isNotEmpty()) redis.delete(keys)
            }
        }
    }

    private val TOUCH = DefaultRedisScript("""
        local idle = tonumber(ARGV[2]) * 1000
        local key = KEYS[1]
        if redis.call('GET', key) ~= ARGV[1] then
          if idle > 0 and redis.call('GET', KEYS[2]) == ARGV[1] then
            key = KEYS[2]
          elseif idle == 0 and redis.call('SISMEMBER', KEYS[3], ARGV[1]) == 1 then
            key = KEYS[3]
          else
            return 0
          end
        end
        if redis.call('GET', KEYS[5]) ~= ARGV[4] then return -1 end
        local now = tonumber(ARGV[5])
        local remaining = tonumber(ARGV[3]) - now
        if remaining <= 0 then return 0 end
        local ttl = redis.call('PTTL', key)
        if ttl == -1 then ttl = remaining end
        if ttl <= 0 then return 0 end
        local target = math.min(idle, remaining)
        local step = math.min(3600000, math.floor(idle / 3))
        if target > ttl and idle - ttl >= step then
          redis.call('PEXPIRE', key, target)
          redis.call('PEXPIRE', KEYS[4], target)
          for i = 6, #KEYS do
            local old = redis.call('PTTL', KEYS[i])
            if old >= 0 and old < target then redis.call('PEXPIRE', KEYS[i], target) end
          end
          ttl = target
        end
        return now + math.min(ttl, remaining)
        """.trimIndent(), Long::class.javaObjectType)

    val CACHE = DefaultRedisScript("""
        local target = tonumber(ARGV[1]) * 1000
        for i, key in ipairs(KEYS) do
          local ttl = redis.call('PTTL', key)
          if ttl == -1 then
            redis.call('SET', key, ARGV[i+1])
          else
            redis.call('SET', key, ARGV[i+1], 'PX', math.max(ttl, target))
          end
        end
        return 1
        """.trimIndent(), Long::class.javaObjectType)

    val ONLINE = DefaultRedisScript("""
        local key = KEYS[1]
        if redis.call('GET', key) ~= ARGV[1] then
          key = KEYS[2]
          if redis.call('GET', key) ~= ARGV[1] then return 0 end
        end
        local ttl = redis.call('PTTL', key)
        if ttl <= 0 then return 0 end
        redis.call('SET', KEYS[3], ARGV[2], 'PX', ttl)
        return 1
        """.trimIndent(), Long::class.javaObjectType)

    private val REVOKE = DefaultRedisScript("""
        local removed = redis.call('SREM', KEYS[3], ARGV[1])
        for i = 1, 2 do
          if redis.call('GET', KEYS[i]) == ARGV[1] then
            removed = removed + redis.call('DEL', KEYS[i])
          end
        end
        if removed > 0 then redis.call('DEL', KEYS[4]) end
        return removed
        """.trimIndent(), Long::class.javaObjectType)
}
