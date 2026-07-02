package com.qadmin

import com.qadmin.common.DataObj
import com.qadmin.common.Public
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.RestController
import java.time.Instant

// 健康检查（对齐 Go：GET / 与 GET <prefix>/）。不在 modules 包下，故不加全局前缀；
// 用 ${app.api-prefix} 占位补一个带前缀的健康端点供部署脚本探活。
@RestController
class HealthController {
    @Public
    @GetMapping("/", "\${app.api-prefix}/")
    fun health(): DataObj<Map<String, Any>> = DataObj.create(mapOf("serverTime" to Instant.now().toString()))
}
