package com.qadmin.shared

import com.qadmin.common.Crypto
import org.slf4j.LoggerFactory
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.data.redis.core.script.DefaultRedisScript
import org.springframework.stereotype.Component
import java.time.Duration
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

// 分布式锁（对齐 distributed_lock.go / distributed_lock.service.ts）：
// SET NX PX 抢锁 + Lua compare-and-pexpire 续租 + Lua compare-and-del 释放。
// 拿不到锁即静默跳过（说明别的实例在跑），用于 cron 多端只跑一次。
@Component
class DistributedLock(private val redis: StringRedisTemplate) {
    private val log = LoggerFactory.getLogger(javaClass)
    private val renewScript = DefaultRedisScript(LuaScripts.LOCK_RENEW, Long::class.java)
    private val releaseScript = DefaultRedisScript(LuaScripts.LOCK_RELEASE, Long::class.java)
    private val scheduler = Executors.newScheduledThreadPool(2) { r ->
        Thread(r, "qadmin-lock-renew").apply { isDaemon = true }
    }

    fun tryAcquire(key: String, ttl: Duration): String? {
        val token = Crypto.lockToken()
        return if (redis.opsForValue().setIfAbsent(key, token, ttl) == true) token else null
    }

    fun renew(key: String, token: String, ttl: Duration): Boolean =
        redis.execute(renewScript, listOf(key), token, ttl.toMillis().toString()) == 1L

    fun release(key: String, token: String): Boolean =
        redis.execute(releaseScript, listOf(key), token) == 1L

    // 拿到锁则起续租定时器并执行 block，结束释放；未拿到返回 null
    fun <T> withLock(key: String, ttl: Duration, block: () -> T): T? {
        val token = tryAcquire(key, ttl) ?: return null
        val interval = (ttl.toMillis() / 3).coerceAtLeast(1000)
        val future = scheduler.scheduleAtFixedRate({
            try {
                if (!renew(key, token, ttl)) log.warn("锁续租失败 $key")
            } catch (e: Exception) {
                log.error("锁续租错误 $key", e)
            }
        }, interval, interval, TimeUnit.MILLISECONDS)
        try {
            return block()
        } finally {
            future.cancel(false)
            try {
                release(key, token)
            } catch (e: Exception) {
                log.error("锁释放错误 $key", e)
            }
        }
    }
}
