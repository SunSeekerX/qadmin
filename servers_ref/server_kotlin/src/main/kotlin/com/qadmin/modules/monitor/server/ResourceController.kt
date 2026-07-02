package com.qadmin.modules.monitor.server

import com.qadmin.common.DataObj
import com.qadmin.common.RequiresPermissions
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController

// 资源监控（对齐 routes.go /monitor/resource/*）：表大小[趋势] + Redis 内存[历史]。
// 全部权限 monitor:resource:list。
@RestController
@RequestMapping("/monitor/resource")
class ResourceController(private val monitorService: MonitorService) {

    @GetMapping("/table-sizes")
    @RequiresPermissions(["monitor:resource:list"])
    fun tableSizes(): Any? = DataObj.create(monitorService.getLatestTableSizes())

    @GetMapping("/table-sizes/trend")
    @RequiresPermissions(["monitor:resource:list"])
    fun tableSizeTrend(
        @RequestParam(required = false) tableName: String?,
        @RequestParam(defaultValue = "7") days: Int,
    ): Any? = DataObj.create(monitorService.getTableSizeTrend(tableName, days))

    @GetMapping("/redis-memory")
    @RequiresPermissions(["monitor:resource:list"])
    fun redisMemory(): Any? = DataObj.create(monitorService.getLatestRedisMemory())

    @GetMapping("/redis-memory/history")
    @RequiresPermissions(["monitor:resource:list"])
    fun redisMemoryHistory(@RequestParam(defaultValue = "24") limit: Long): Any? =
        DataObj.create(monitorService.getRedisMemoryHistory(limit))
}
