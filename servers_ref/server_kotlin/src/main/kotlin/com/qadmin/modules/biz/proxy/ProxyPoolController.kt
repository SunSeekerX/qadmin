package com.qadmin.modules.biz.proxy

import com.qadmin.common.BusinessType
import com.qadmin.common.DataObj
import com.qadmin.common.Keep
import com.qadmin.common.Log
import com.qadmin.common.Public
import com.qadmin.common.RequiresPermissions
import org.springframework.web.bind.annotation.DeleteMapping
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.ModelAttribute
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.PostMapping
import org.springframework.web.bind.annotation.PutMapping
import org.springframework.web.bind.annotation.RequestBody
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter

// 代理池控制器（对标 NestJS ProxyPoolController，42 端点）。前缀 /api-kotlin 由 WebConfig 自动加。
// 响应契约：biz 列表/详情走 DataObj.create（前端读 res.data.rows/res.data；NestJS 全包 data）。
// 固定路径必须在 :id 之前声明（Spring 精确匹配优先，但顺序保持与 NestJS 一致便于核对）。
// 权限：biz:proxy:add/edit/remove/list（写操作带权限，读操作仅需登录态）。
// SSE 端点 @Public(ticket 认证) + @Keep(跳过响应包装，原样流式输出)。
@RestController
@RequestMapping("/proxy")
class ProxyPoolController(
    private val proxyPoolService: ProxyPoolService,
    private val proxyHealthService: ProxyHealthService,
    private val proxyStatsChService: ProxyStatsChService,
    private val tlsFingerprintService: TlsFingerprintService,
    private val proxyStressService: ProxyStressService,
) {

    // 1. 页面初始化数据
    @GetMapping("/init")
    fun init(): Any? = DataObj.create(proxyPoolService.getInitData(proxyHealthService.getConfig()))

    // 2. 路由表状态（调试）
    @GetMapping("/route-stats")
    fun getRouteStats(): Any? = DataObj.create(proxyPoolService.getRouteStats())

    // 3. 代理列表（前端读 res.data.rows / res.data.total）
    @GetMapping("/list")
    fun list(@ModelAttribute query: QueryProxyDto): Any? {
        val (rows, total) = proxyPoolService.findAll(query)
        return DataObj.create(mapOf("rows" to rows, "total" to total))
    }

    // 4. 批量删除
    @DeleteMapping("/batch/{ids}")
    @RequiresPermissions(["biz:proxy:remove"])
    @Log(title = "代理池管理", businessType = BusinessType.DELETE)
    fun deleteMany(@PathVariable ids: String): Any? {
        val idArr = ids.split(",").mapNotNull { it.trim().toIntOrNull() }
        proxyPoolService.deleteMany(idArr)
        return DataObj.create(mapOf("message" to "已删除 ${idArr.size} 个代理"))
    }

    // 5. 触发全部健康检查
    @PostMapping("/health-check/all")
    @RequiresPermissions(["biz:proxy:edit"])
    fun healthCheckAll(): Any? {
        val started = proxyHealthService.tryManualCheckAll()
        return DataObj.create(mapOf("started" to started, "message" to if (started) "健康检查完成" else "已有健康检查在进行中，请稍后重试"))
    }

    // ========== 压测（固定路径，必须在 :id 前面）==========

    // 6. 启动压测
    @PostMapping("/stress-test")
    @RequiresPermissions(["biz:proxy:edit"])
    fun stressTestStart(@RequestBody body: StressTestRequestDto): Any? = DataObj.create(proxyStressService.startTask(body))

    // 7. 压测 SSE 实时进度（ticket 认证，无需 JWT；@Keep 原样流式）
    @Public
    @Keep
    @GetMapping("/stress-test/stream/{taskId}")
    fun stressTestStream(@PathVariable taskId: String, @RequestParam(required = false) ticket: String?): SseEmitter =
        proxyStressService.streamSSE(taskId, ticket)

    // 8. 停止压测
    @PostMapping("/stress-test/stop/{taskId}")
    @RequiresPermissions(["biz:proxy:edit"])
    fun stressTestStop(@PathVariable taskId: String): Any? {
        proxyStressService.stopTask(taskId)
        return DataObj.create(mapOf("message" to "已停止"))
    }

    // 9. 压测任务列表
    @GetMapping("/stress-test/tasks")
    fun stressTestTasks(): Any? = DataObj.create(proxyStressService.listTasks())

    // 10. 预设压测目标
    @GetMapping("/stress-test/targets")
    fun stressTestTargets(): Any? = DataObj.create(proxyStressService.getPresetTargets())

    // ========== 配置管理 ==========

    // 11. 获取健康检查配置
    @GetMapping("/config/health-check")
    fun getHealthCheckConfig(): Any? = DataObj.create(proxyHealthService.getConfig())

    // 12. 更新健康检查配置
    @PutMapping("/config/health-check")
    @RequiresPermissions(["biz:proxy:edit"])
    fun updateHealthCheckConfig(@RequestBody dto: UpdateHealthCheckConfigDto): Any? = DataObj.create(proxyHealthService.updateConfig(dto))

    // 13. 获取传输层配置
    @GetMapping("/config/transport")
    fun getTransportConfig(): Any? = DataObj.create(proxyPoolService.getTransportConfig())

    // 14. 更新传输层配置
    @PutMapping("/config/transport")
    @RequiresPermissions(["biz:proxy:edit"])
    fun updateTransportConfig(@RequestBody dto: UpdateTransportConfigDto): Any? = DataObj.create(proxyPoolService.updateTransportConfig(dto))

    // ========== 分组管理 ==========

    // 15. 分组列表（前端读 res.data.rows）
    @GetMapping("/group/list")
    fun listGroups(): Any? = DataObj.create(mapOf("rows" to proxyPoolService.findAllGroups()))

    // 16. 创建分组
    @PostMapping("/group")
    @RequiresPermissions(["biz:proxy:add"])
    @Log(title = "代理池管理", businessType = BusinessType.INSERT)
    fun createGroup(@RequestBody dto: CreateProxyGroupDto): Any? {
        val group = proxyPoolService.createGroup(dto)
        return DataObj.create(mapOf("id" to group.id, "message" to "创建成功"))
    }

    // 17. 更新分组
    @PutMapping("/group/{id}")
    @RequiresPermissions(["biz:proxy:edit"])
    @Log(title = "代理池管理", businessType = BusinessType.UPDATE)
    fun updateGroup(@PathVariable id: Int, @RequestBody dto: UpdateProxyGroupDto): Any? {
        proxyPoolService.updateGroup(id, dto)
        return DataObj.create(mapOf("message" to "更新成功"))
    }

    // 18. 删除分组
    @DeleteMapping("/group/{id}")
    @RequiresPermissions(["biz:proxy:remove"])
    @Log(title = "代理池管理", businessType = BusinessType.DELETE)
    fun deleteGroup(@PathVariable id: Int): Any? {
        proxyPoolService.deleteGroup(id)
        return DataObj.create(mapOf("message" to "删除成功"))
    }

    // 19. 批量获取代理的分组（返回 Record<proxyId, groupId[]>，前端读 res.data）
    @PostMapping("/groups/batch")
    fun getProxiesGroups(@RequestBody dto: ProxiesGroupsBatchDto): Any? = DataObj.create(proxyPoolService.getProxiesGroupIds(dto.proxyIds))

    // ========== ClickHouse 统计（降级，固定路径在 :id 前）==========

    // 20. 统计仪表盘
    @GetMapping("/stats/dashboard")
    fun getDashboard(@ModelAttribute dto: ProxyStatsDashboardDto): Any? = DataObj.create(proxyStatsChService.queryDashboard(dto.timeRange ?: "1h"))

    // 21. 切换日志
    @GetMapping("/stats/switch-logs")
    fun getSwitchLogs(@ModelAttribute dto: ProxySwitchLogQueryDto): Any? {
        val pageSize = dto.pageSize.toInt().coerceAtLeast(1)
        val pageNum = dto.pageNum.toInt().coerceAtLeast(1)
        return DataObj.create(proxyStatsChService.querySwitchLogs(dto.proxyId, dto.switchSource, dto.contextKey, pageSize, (pageNum - 1) * pageSize))
    }

    // ========== TLS 指纹配置（固定路径在 :id 前）==========

    // 22. TLS 指纹配置列表（前端读 res.data.rows）
    @GetMapping("/tls-profiles/list")
    fun listTlsProfiles(): Any? = DataObj.create(mapOf("rows" to tlsFingerprintService.findAll()))

    // 23. TLS 指纹配置详情
    @GetMapping("/tls-profiles/{id}")
    fun getTlsProfile(@PathVariable id: Int): Any? = DataObj.create(tlsFingerprintService.findById(id))

    // 24. 创建 TLS 指纹配置
    @PostMapping("/tls-profiles")
    @RequiresPermissions(["biz:proxy:add"])
    @Log(title = "代理池管理", businessType = BusinessType.INSERT)
    fun createTlsProfile(@RequestBody dto: CreateTlsFingerprintProfileDto): Any? {
        val profile = tlsFingerprintService.create(dto)
        return DataObj.create(mapOf("id" to profile.id, "message" to "创建成功"))
    }

    // 25. 更新 TLS 指纹配置
    @PutMapping("/tls-profiles/{id}")
    @RequiresPermissions(["biz:proxy:edit"])
    @Log(title = "代理池管理", businessType = BusinessType.UPDATE)
    fun updateTlsProfile(@PathVariable id: Int, @RequestBody dto: UpdateTlsFingerprintProfileDto): Any? {
        tlsFingerprintService.update(id, dto)
        return DataObj.create(mapOf("message" to "更新成功"))
    }

    // 26. 删除 TLS 指纹配置
    @DeleteMapping("/tls-profiles/{id}")
    @RequiresPermissions(["biz:proxy:remove"])
    @Log(title = "代理池管理", businessType = BusinessType.DELETE)
    fun deleteTlsProfile(@PathVariable id: Int): Any? {
        tlsFingerprintService.remove(id)
        return DataObj.create(mapOf("message" to "删除成功"))
    }

    // 27. 测试 TLS 指纹配置
    @PostMapping("/tls-profiles/test")
    @RequiresPermissions(["biz:proxy:edit"])
    fun testTlsProfile(@RequestBody dto: TestTlsFingerprintProfileDto): Any? =
        DataObj.create(tlsFingerprintService.testProfile(dto.host ?: "", dto.port ?: 443, dto.profileId))

    // 28. 批量检查代理 URL
    @PostMapping("/batch-check")
    @RequiresPermissions(["biz:proxy:edit"])
    fun batchCheckUrls(@RequestBody dto: BatchCheckUrlsDto): Any? {
        val urls = dto.urls
        if (urls.isNullOrEmpty()) return DataObj.create(mapOf("results" to emptyList<Any>(), "truncated" to false, "total" to 0, "checked" to 0))
        val truncated = urls.size > 100
        val capped = urls.take(100)
        val results = proxyHealthService.checkProxyUrls(capped)
        return DataObj.create(mapOf("results" to results, "truncated" to truncated, "total" to urls.size, "checked" to capped.size))
    }

    // ========== :id 参数路由（必须在所有固定路径之后）==========

    // 29. 代理详情
    @GetMapping("/{id}")
    fun getById(@PathVariable id: Int): Any? = DataObj.create(proxyPoolService.findById(id))

    // 30. per-context 统计
    @GetMapping("/{id}/context-stats")
    fun getContextStats(@PathVariable id: Int): Any? = DataObj.create(proxyPoolService.getProxyContextStats(id))

    // 31. 创建代理
    @PostMapping
    @RequiresPermissions(["biz:proxy:add"])
    @Log(title = "代理池管理", businessType = BusinessType.INSERT)
    fun create(@RequestBody dto: CreateProxyDto): Any? {
        val proxy = proxyPoolService.create(dto)
        return DataObj.create(mapOf("id" to proxy.id, "message" to "创建成功"))
    }

    // 32. 批量创建
    @PostMapping("/batch")
    @RequiresPermissions(["biz:proxy:add"])
    @Log(title = "代理池管理", businessType = BusinessType.INSERT)
    fun createMany(@RequestBody dto: CreateManyProxyDto): Any? {
        val result = proxyPoolService.createMany(dto.items)
        val created = result["created"] as Int
        val failed = result["failed"] as Int
        val msg = if (failed > 0) "已创建 $created 个，失败 $failed 个" else "已创建 $created 个代理"
        return DataObj.create(result + ("message" to msg))
    }

    // 33. 更新代理
    @PutMapping("/{id}")
    @RequiresPermissions(["biz:proxy:edit"])
    @Log(title = "代理池管理", businessType = BusinessType.UPDATE)
    fun update(@PathVariable id: Int, @RequestBody dto: UpdateProxyDto): Any? {
        proxyPoolService.update(id, dto)
        return DataObj.create(mapOf("message" to "更新成功"))
    }

    // 34. 删除代理
    @DeleteMapping("/{id}")
    @RequiresPermissions(["biz:proxy:remove"])
    @Log(title = "代理池管理", businessType = BusinessType.DELETE)
    fun delete(@PathVariable id: Int): Any? {
        proxyPoolService.delete(id)
        return DataObj.create(mapOf("message" to "删除成功"))
    }

    // 35. 健康检查单个代理
    @PostMapping("/{id}/health-check")
    @RequiresPermissions(["biz:proxy:edit"])
    fun healthCheck(@PathVariable id: Int): Any? {
        val r = proxyHealthService.checkProxyById(id)
        return DataObj.create(mapOf("healthy" to r.healthy, "latencyMs" to r.latencyMs, "statusCode" to r.statusCode, "error" to r.error, "request" to r.request))
    }

    // 36. 质量检测
    @PostMapping("/{id}/quality-check")
    @RequiresPermissions(["biz:proxy:edit"])
    fun qualityCheck(@PathVariable id: Int): Any? = DataObj.create(proxyHealthService.checkProxyQuality(id))

    // 37. 健康检查历史
    @GetMapping("/{id}/health-history")
    fun getHealthHistory(@PathVariable id: Int): Any? = DataObj.create(proxyHealthService.getHealthHistory(id))

    // 38. 清除健康检查历史
    @DeleteMapping("/{id}/health-history")
    @RequiresPermissions(["biz:proxy:remove"])
    fun clearHealthHistory(@PathVariable id: Int): Any? {
        proxyHealthService.clearHealthHistory(id)
        return DataObj.create(mapOf("message" to "已清除"))
    }

    // 39. 获取代理的分组（前端读 res.data.groupIds）
    @GetMapping("/{id}/groups")
    fun getProxyGroups(@PathVariable id: Int): Any? = DataObj.create(mapOf("groupIds" to proxyPoolService.getProxyGroupIds(id)))

    // 40. 设置代理的分组
    @PutMapping("/{id}/groups")
    @RequiresPermissions(["biz:proxy:edit"])
    @Log(title = "代理池管理", businessType = BusinessType.UPDATE)
    fun setProxyGroups(@PathVariable id: Int, @RequestBody dto: SetProxyGroupsDto): Any? {
        proxyPoolService.setProxyGroups(id, dto.groupIds ?: emptyList())
        return DataObj.create(mapOf("message" to "设置成功"))
    }

    // 41. 单代理延迟趋势（CH 降级）
    @GetMapping("/{id}/latency-trend")
    fun getLatencyTrend(@PathVariable id: Int, @ModelAttribute dto: ProxyStatsQueryDto): Any? =
        DataObj.create(proxyStatsChService.queryLatencyTrend(id, dto.timeRange ?: "1h", dto.contextKey))

    // 42. 单代理 Context 历史（CH 降级）
    @GetMapping("/{id}/context-history")
    fun getContextHistory(@PathVariable id: Int, @ModelAttribute dto: ProxyStatsQueryDto): Any? =
        DataObj.create(proxyStatsChService.queryContextHistory(id, dto.timeRange ?: "1h"))
}
