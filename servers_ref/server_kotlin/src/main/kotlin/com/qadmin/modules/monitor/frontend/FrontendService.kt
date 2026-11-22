package com.qadmin.modules.monitor.frontend

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.shared.ClickHouseClient
import com.qadmin.shared.RedisKeys
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.scheduling.annotation.Scheduled
import org.springframework.stereotype.Service

// Both JVM workers compile their own local native engine; no runtime backend forwarding.
@Service
class FrontendService(mapper: ObjectMapper, ch: ClickHouseClient, store: FrontendStore, redis: StringRedisTemplate, private val props: com.qadmin.config.AppProps) {
    val engine = FrontendEngine(mapper, object : FrontendEngine.Ch {
        @Suppress("UNCHECKED_CAST")
        override fun query(sql: String, params: MutableMap<String, Any>): MutableList<MutableMap<String, Any>> =
            ch.query(sql, params).map { LinkedHashMap(it) as MutableMap<String, Any> }.toMutableList()
        override fun insert(table: String, rows: MutableList<MutableMap<String, Any>>) = ch.insert(table, rows)
        override fun command(sql: String, params: MutableMap<String, Any>) = ch.frontendCommand(sql, params)
    }, store, redis, RedisKeys.FRONTEND)
    @Scheduled(fixedDelay = 10000, initialDelay = 10000)
    fun maintain() { if (!props.disableCron) engine.maintain() }
}
