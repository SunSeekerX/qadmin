package com.qadmin.modules.system.config

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.ApiException
import com.qadmin.common.PageQuery
import com.qadmin.common.TimeUtil
import com.qadmin.shared.RedisKeys
import org.slf4j.LoggerFactory
import org.springframework.data.redis.core.ScanOptions
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.stereotype.Service

// 系统参数服务（对标 NestJS SysConfigService、Go ConfigService）
// 按 key 懒查缓存到 L2 Redis(RedisKeys.sysConfig)；改/删 config 时 DEL 对应 key
@Service
class ConfigService(
    private val configMapper: ConfigMapper,
    private val redis: StringRedisTemplate,
) {

    private val log = LoggerFactory.getLogger(javaClass)

    // 分页查询
    fun list(query: ConfigListQuery): Pair<List<ConfigEntity>, Long> {
        val page: Page<ConfigEntity> = query.toPage()
        val result = configMapper.selectPage(page, buildWrapper(query))
        return result.records to result.total
    }

    // 导出用全量查询（最多 10000 条，对齐 Go Export）
    fun listForExport(query: ConfigListQuery): List<ConfigEntity> {
        val wrapper = buildWrapper(query).last("limit 10000")
        return configMapper.selectList(wrapper)
    }

    private fun buildWrapper(query: ConfigListQuery): QueryWrapper<ConfigEntity> {
        val wrapper = QueryWrapper<ConfigEntity>()
        if (!query.configName.isNullOrBlank()) wrapper.like("config_name", query.configName)
        if (!query.configKey.isNullOrBlank()) wrapper.like("config_key", query.configKey)
        if (!query.configType.isNullOrBlank()) wrapper.eq("config_type", query.configType)
        if (!query.beginTime.isNullOrBlank()) wrapper.ge("create_time", TimeUtil.bizDayStartUtc(query.beginTime!!))
        if (!query.endTime.isNullOrBlank()) wrapper.lt("create_time", TimeUtil.bizNextDayStartUtc(query.endTime!!))
        return wrapper
    }

    // 按 ID 查询
    fun getById(configId: Int): ConfigEntity =
        configMapper.selectById(configId) ?: throw ApiException("配置不存在")

    // 按 key 懒查参数值（缓存）。不存在缓存空串(对齐 NestJS lazyFindByConfigKey)
    fun lazyGetByKey(configKey: String): String {
        val cacheKey = RedisKeys.sysConfig(configKey)
        val cached = redis.opsForValue().get(cacheKey)
        if (cached != null) return cached
        val value = configMapper.selectByConfigKey(configKey)?.configValue ?: ""
        redis.opsForValue().set(cacheKey, value, RedisKeys.TTL_CONFIG_CACHE)
        return value
    }

    // 创建（config_key 唯一校验）
    fun create(entity: ConfigEntity) {
        if (existsByKey(entity.configKey, null)) throw ApiException("参数键值已存在，请更换")
        configMapper.insert(entity)
        evict(entity.configKey)
        broadcastConfigChange()
    }

    // 更新
    fun update(entity: ConfigEntity) {
        if (entity.configId == null) throw ApiException("缺少参数主键")
        if (existsByKey(entity.configKey, entity.configId)) throw ApiException("参数键值已存在，请更换")
        // 取旧 key 以便变更后清旧缓存
        val oldKey = configMapper.selectById(entity.configId)?.configKey
        configMapper.updateById(entity)
        evict(oldKey)
        evict(entity.configKey)
        broadcastConfigChange()
    }

    // 删除
    fun deleteConfigs(configIds: List<Int>) {
        if (configIds.isEmpty()) return
        val keys = configIds.mapNotNull { configMapper.selectById(it)?.configKey }
        configMapper.deleteBatchIds(configIds)
        keys.forEach { evict(it) }
        broadcastConfigChange()
    }

    // 刷新缓存：scan 删除 qadmin:sys:config:*
    fun refreshCache() {
        val keys = scanKeys(RedisKeys.sysConfig("*"))
        if (keys.isNotEmpty()) redis.delete(keys)
        broadcastConfigChange()
    }

    // 跨进程广播配置变更（对齐 NestJS broadcastConfigChange）
    // 多后端共享 Redis，改配置必须 publish 让持 L1 内存缓存的 NestJS 失效
    // INCR 版本号后 PUBLISH，version 作为消息体（String）
    private fun broadcastConfigChange() {
        try {
            val version = redis.opsForValue().increment(RedisKeys.CONFIG_VERSION)
            redis.convertAndSend(RedisKeys.CONFIG_REFRESH_CHANNEL, version.toString())
        } catch (e: Exception) {
            // 广播失败不阻塞主流程：L2 缓存已清，他端 TTL 过期可自愈
            log.warn("配置变更广播失败", e)
        }
    }

    // SCAN 游标遍历收集匹配 key（禁用 KEYS）
    private fun scanKeys(pattern: String): List<String> {
        val result = ArrayList<String>()
        val options = ScanOptions.scanOptions().match(pattern).count(100).build()
        redis.scan(options).use { cursor ->
            while (cursor.hasNext()) result.add(cursor.next())
        }
        return result
    }

    // key 是否已存在(排除自身)
    private fun existsByKey(configKey: String?, excludeId: Int?): Boolean {
        if (configKey.isNullOrBlank()) return false
        val wrapper = QueryWrapper<ConfigEntity>().eq("config_key", configKey)
        if (excludeId != null) wrapper.ne("config_id", excludeId)
        return configMapper.selectCount(wrapper) > 0
    }

    private fun evict(configKey: String?) {
        if (!configKey.isNullOrBlank()) redis.delete(RedisKeys.sysConfig(configKey))
    }
}

// 系统参数列表查询
class ConfigListQuery : PageQuery() {
    var configName: String? = null
    var configKey: String? = null
    var configType: String? = null
    var beginTime: String? = null
    var endTime: String? = null
}
