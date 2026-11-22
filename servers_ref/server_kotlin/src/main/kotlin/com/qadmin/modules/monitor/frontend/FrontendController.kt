package com.qadmin.modules.monitor.frontend

import com.fasterxml.jackson.databind.JsonNode
import com.qadmin.common.*
import com.qadmin.shared.RedisKeys
import org.springframework.data.redis.core.StringRedisTemplate
import com.fasterxml.jackson.databind.ObjectMapper
import org.springframework.web.bind.annotation.*

@RestController
@RequestMapping("/monitor/frontend")
class FrontendController(private val service: FrontendService, private val redis: StringRedisTemplate, private val mapper: ObjectMapper) {
    private fun platform() {
        val user = UserContext.require()
        if (user.tenantId != 0) throw ApiException("仅平台管理员可访问",403)
    }
    @GetMapping("/config") @RequiresPermissions(["monitor:frontend:list"])
    fun config(): Any { platform(); return DataObj.create(service.engine.config(true)) }
    @PutMapping("/config") @RequiresPermissions(["monitor:frontend:edit"])
    fun save(@RequestBody input: JsonNode): Any { platform(); return DataObj.create(service.engine.saveConfig(input)) }
    @GetMapping("/events") @RequiresPermissions(["monitor:frontend:list"])
    fun events(@RequestParam query: Map<String,String>): Any { platform(); return DataObj.create(service.engine.events(query)) }
    @GetMapping("/summary") @RequiresPermissions(["monitor:frontend:list"])
    fun summary(@RequestParam query: Map<String,String>): Any { platform(); return DataObj.create(service.engine.summary(query)) }
    @GetMapping("/alerts") @RequiresPermissions(["monitor:frontend:list"])
    fun alerts(@RequestParam query: Map<String,String>): Any { platform(); return DataObj.create(service.engine.alertHistory(query)) }
}
