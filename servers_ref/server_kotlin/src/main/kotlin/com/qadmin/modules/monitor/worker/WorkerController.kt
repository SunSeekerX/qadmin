package com.qadmin.modules.monitor.worker

import com.qadmin.common.DataObj
import com.qadmin.common.RequiresPermissions
import com.qadmin.shared.WorkerRegistry
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController

// Worker 监控（对齐 routes.go /monitor/worker/*）：list/metrics/trends，直接转发 WorkerRegistry。
@RestController
@RequestMapping("/monitor/worker")
class WorkerController(private val workerRegistry: WorkerRegistry) {

    @GetMapping("/list")
    @RequiresPermissions(["monitor:resource:list"])
    fun list(): Any? = DataObj.create(workerRegistry.getWorkerList())

    @GetMapping("/metrics")
    @RequiresPermissions(["monitor:resource:list"])
    fun metrics(): Any? = DataObj.create(workerRegistry.getAllWorkerMetrics())

    @GetMapping("/trends")
    @RequiresPermissions(["monitor:resource:list"])
    fun trends(@RequestParam(required = false) workerId: String?): Any? =
        DataObj.create(workerRegistry.getWorkerTrends(workerId))
}
