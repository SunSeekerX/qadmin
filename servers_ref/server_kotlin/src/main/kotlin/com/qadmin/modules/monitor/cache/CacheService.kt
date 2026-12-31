package com.qadmin.modules.monitor.cache

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.common.ApiException
import com.qadmin.shared.RedisKeys
import org.springframework.data.redis.core.ScanOptions
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.stereotype.Service

// 缓存监控服务（对齐 NestJS mon_cache.service.ts / mon_cache.constant.ts）：
// getNames 返回 15 个粒度前缀（与 NestJS cacheList 逐字一致）；SCAN 列 key；读值；清理。
// 禁用 KEYS，统一 SCAN（count=200）；前缀全从 RedisKeys.* 取，禁硬编码。
@Service
class CacheService(
    private val redis: StringRedisTemplate,
    private val mapper: ObjectMapper,
) {
    // 缓存名 → 说明（对齐 NestJS cacheList，cacheName 即 key 前缀段）
    private data class CacheEntry(val cacheName: String, val remark: String)

    private val cacheList = listOf(
        CacheEntry(RedisKeys.CAPTCHA_PREFIX, "验证码"),
        CacheEntry(RedisKeys.ADMIN_TOKEN_PREFIX, "用户Token"),
        CacheEntry(RedisKeys.ADMIN_TOKENS_PREFIX, "用户多会话Token"),
        CacheEntry(RedisKeys.ADMIN_VERSION_PREFIX, "Token版本号"),
        CacheEntry(RedisKeys.ADMIN_NAME_PREFIX, "用户名缓存"),
        CacheEntry(RedisKeys.ADMIN_NICK_NAME_PREFIX, "昵称缓存"),
        CacheEntry(RedisKeys.ADMIN_DEPT_ID_PREFIX, "部门ID缓存"),
        CacheEntry(RedisKeys.ADMIN_DEPT_NAME_PREFIX, "部门名缓存"),
        CacheEntry(RedisKeys.ADMIN_PERMISSIONS_PREFIX, "用户权限"),
        CacheEntry(RedisKeys.ADMIN_ROLE_KEYS_PREFIX, "角色标识"),
        CacheEntry(RedisKeys.ADMIN_ROLES_PREFIX, "用户角色"),
        CacheEntry(RedisKeys.ADMIN_ONLINE_PREFIX, "在线用户"),
        CacheEntry(RedisKeys.ADMIN_LOGIN_ATTEMPTS_PREFIX, "登录失败计数"),
        CacheEntry(RedisKeys.SYS_CONFIG_PREFIX, "系统配置缓存"),
        CacheEntry(RedisKeys.SYS_DICT_PREFIX, "系统字典缓存"),
    )

    fun getNames(): List<Map<String, Any?>> = cacheList.map {
        mapOf("cacheName" to it.cacheName, "remark" to it.remark)
    }

    // 某缓存名下的所有 key（SCAN ${cacheName}:*，对齐 NestJS getKeys）
    fun getKeys(cacheName: String): List<String> {
        assertCacheName(cacheName)
        return scanKeys("$cacheName:*", 200)
    }

    // 读单个缓存 key 的值（按类型序列化，对齐 NestJS getValue）
    fun getValue(cacheName: String, cacheKey: String): Map<String, Any?> {
        if (cacheName.isBlank() || cacheKey.isBlank()) throw ApiException("参数错误", 500)
        assertCacheName(cacheName)
        assertCacheKey(cacheKey)
        assertCacheKeyBelongsToName(cacheName, cacheKey)
        val type = redis.type(cacheKey).code()
        if (type == "none") throw ApiException("缓存不存在", 500)
        val value: String = when (type) {
            "string" -> redis.opsForValue().get(cacheKey) ?: ""
            "hash" -> mapper.writerWithDefaultPrettyPrinter()
                .writeValueAsString(redis.opsForHash<String, String>().entries(cacheKey))
            "list" -> mapper.writerWithDefaultPrettyPrinter()
                .writeValueAsString(redis.opsForList().range(cacheKey, 0, 99) ?: emptyList<String>())
            "set" -> mapper.writerWithDefaultPrettyPrinter()
                .writeValueAsString(redis.opsForSet().members(cacheKey) ?: emptySet<String>())
            "zset" -> mapper.writerWithDefaultPrettyPrinter()
                .writeValueAsString(
                    redis.opsForZSet().rangeWithScores(cacheKey, 0, 99)
                        ?.map { mapOf("value" to it.value, "score" to it.score) } ?: emptyList<Any>(),
                )
            else -> type
        }
        return linkedMapOf(
            "cacheName" to cacheName,
            "cacheKey" to cacheKey,
            "cacheValue" to value,
        )
    }

    // 清空某缓存名下所有 key（边扫边删，对齐 NestJS clearCacheName）
    // 不先攒全量列表再单次 DEL：分类 key 海量时会攒出超大列表阻塞 Redis；按批删除控制单次命令体量
    fun clearCacheName(cacheName: String) {
        assertCacheName(cacheName)
        clearPrefix(cacheName)
        if (cacheName == RedisKeys.ADMIN_TOKENS_PREFIX) clearPrefix(RedisKeys.ADMIN_SESSION_TOKEN_PREFIX)
    }

    private fun clearPrefix(cacheName: String) {
        val options = ScanOptions.scanOptions().match("$cacheName:*").count(200).build()
        redis.scan(options).use { cursor ->
            val batch = ArrayList<String>(BATCH_SIZE)
            while (cursor.hasNext()) {
                batch.add(cursor.next())
                if (batch.size >= BATCH_SIZE) {
                    redis.delete(batch)
                    batch.clear()
                }
            }
            if (batch.isNotEmpty()) redis.delete(batch)
        }
    }

    // 清空单个 key（对齐 NestJS clearCacheKey）
    fun clearCacheKey(cacheKey: String) {
        if (cacheKey.isBlank()) return
        assertCacheKey(cacheKey)
        redis.delete(cacheKey)
    }

    // 清空全部白名单缓存（对齐 NestJS clearCacheAll：逐名调 clearCacheName）
    fun clearCacheAll() = cacheList.forEach { clearCacheName(it.cacheName) }

    // 安全边界：cacheName 必须在白名单，防止读/删运行态 key（锁/worker 注册等）
    private fun assertCacheName(cacheName: String) {
        if (cacheList.none { it.cacheName == cacheName }) throw ApiException("禁止访问该缓存分类", 500)
    }

    // cacheKey 必须以某白名单 cacheName + ":" 开头
    private fun assertCacheKey(cacheKey: String) {
        if (cacheList.none { cacheKey.startsWith("${it.cacheName}:") }) throw ApiException("禁止访问该缓存 key", 500)
    }

    // cacheKey 必须属于指定 cacheName
    private fun assertCacheKeyBelongsToName(cacheName: String, cacheKey: String) {
        if (!cacheKey.startsWith("$cacheName:")) throw ApiException("禁止访问该缓存 key", 500)
    }

    // SCAN 游标遍历收集匹配 key（禁用 KEYS）
    private fun scanKeys(pattern: String, count: Long): List<String> {
        val result = ArrayList<String>()
        val options = ScanOptions.scanOptions().match(pattern).count(count).build()
        redis.scan(options).use { cursor ->
            while (cursor.hasNext()) result.add(cursor.next())
        }
        return result
    }

    companion object {
        // clearCacheName 边扫边删的单批上限，控制单次 DEL 命令体量
        private const val BATCH_SIZE = 500
    }
}

