package com.qadmin.modules.monitor.diagnostics

import com.qadmin.common.DataObj
import com.qadmin.common.RequiresPermissions
import com.qadmin.common.RequiresRoles
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.PostMapping
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController

// 性能诊断管理端（JWT + admin 角色）：后台 UI 用，对齐 NestJS MonDiagnosticsController / server_java DiagnosticsController
// AI 走 /monitor/diag/*（独立 diag key 认证），两套通道并存互不影响；返回值经 ResponseWrapAdvice 包成 {code,msg,data}
// 注：本端权限/角色逐方法标注（NestJS 是类级 perms + 方法级 role，语义等价）
@RestController
@RequestMapping("/monitor")
class DiagnosticsController(
    private val diagnostics: DiagnosticsService,
    private val profileBus: DiagProfileBusService,
) {

    // CPU 采样分析（JFR，阻塞 seconds 秒后返回）；worker 指定采样目标进程，all=全部可采 worker
    @GetMapping("/diagnostics/cpu-profile")
    @RequiresPermissions(["monitor:diagnostics:list"])
    @RequiresRoles(["admin"])
    fun runCpuProfile(
        @RequestParam(required = false) seconds: String?,
        @RequestParam(required = false) top: String?,
        @RequestParam(required = false) format: String?,
        @RequestParam(required = false) worker: String?,
    ): Any? = DataObj.create(profileBus.dispatch(worker, clamp(seconds, 10, 1, 60), clamp(top, 30, 1, 200), format == "raw"))

    // 在线 worker 列表（供采样选择目标进程）
    @GetMapping("/diagnostics/workers")
    @RequiresPermissions(["monitor:diagnostics:list"])
    @RequiresRoles(["admin"])
    fun listWorkers(): Any? = DataObj.create(profileBus.listWorkers())

    // 实时运行指标（1 秒窗口实测 CPU%/内存/uptime）
    @GetMapping("/diagnostics/realtime")
    @RequiresPermissions(["monitor:diagnostics:list"])
    @RequiresRoles(["admin"])
    fun getRealtimeStats(): Any? = DataObj.create(diagnostics.getRealtimeStats())

    // AI 综合诊断报告（与 /monitor/diag/report 同款）
    @GetMapping("/diagnostics/report")
    @RequiresPermissions(["monitor:diagnostics:list"])
    @RequiresRoles(["admin"])
    fun getReport(): Any? = DataObj.create(diagnostics.getAiReport())

    // 获取 AI 诊断 Key（密钥敏感，锁定超管）
    @GetMapping("/diagnostics/diag-key")
    @RequiresPermissions(["monitor:diagnostics:list"])
    @RequiresRoles(["admin"])
    fun getDiagKey(): Any? = DataObj.create(linkedMapOf("key" to diagnostics.getDiagKey()))

    // 生成/重置 AI 诊断 Key（密钥敏感，锁定超管）
    @PostMapping("/diagnostics/diag-key/regenerate")
    @RequiresPermissions(["monitor:diagnostics:list"])
    @RequiresRoles(["admin"])
    fun regenerateDiagKey(): Any? = DataObj.create(linkedMapOf("key" to diagnostics.regenerateDiagKey()))

    // 解析数值入参并夹取范围（parseInt 失败用默认值）
    private fun clamp(v: String?, def: Int, min: Int, max: Int): Int {
        val n = v?.trim()?.takeIf { it.isNotEmpty() }?.toIntOrNull() ?: def
        return minOf(max, maxOf(min, n))
    }
}
