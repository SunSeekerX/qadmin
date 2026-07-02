package com.qadmin.modules.monitor.server

import com.qadmin.common.DataObj
import com.qadmin.common.RequiresPermissions
import com.qadmin.modules.monitor.clickhouse.ClickHouseMonitorService
import com.qadmin.shared.WorkerRegistry
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RestController

// 服务器/仪表盘监控（对齐 routes.go /monitor/dashboard /monitor/server）。
@RestController
@RequestMapping("/monitor")
class MonitorController(
    private val monitorService: MonitorService,
    private val workerRegistry: WorkerRegistry,
    private val clickHouseMonitorService: ClickHouseMonitorService,
) {
    // 仪表盘聚合：server/mysql/redis/clickhouse/process/cluster（敏感运维面，需 monitor:dashboard:query）。
    // clickhouse 卡片：CH 弱依赖，不可用时 getOverview 返回 connected=false（不抛，不阻塞其他卡片）。
    @GetMapping("/dashboard")
    @RequiresPermissions(["monitor:dashboard:query"])
    fun dashboard(): Any? =
        DataObj.create(monitorService.getDashboard(workerRegistry.getAllWorkerMetrics()) + ("clickhouse" to clickHouseMonitorService.getOverview()))

    // 服务器详情（对齐 NestJS mon_server.controller.ts GET /monitor/server）。
    @GetMapping("/server")
    @RequiresPermissions(["monitor:server:query"])
    fun server(): Any? = DataObj.create(monitorService.getServerInfo())
}
