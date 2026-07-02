package com.qadmin.modules.monitor.diagnostics

import com.qadmin.common.DataObj
import com.qadmin.common.Public
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.RequestHeader
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController

// AI 诊断接口（对齐 NestJS MonDiagController / server_java DiagController）：持 diag key 免登录访问。Key 走请求头 X-Diag-Key（不进 URL）
// 公开通道默认关闭（env MON_DIAG_PUBLIC_ENABLED=true 才开），未开时所有端点 404；已开但 Key 无效/未配置时 401
// 带 @Public 跳过 JWT 鉴权；鉴权改由 assertDiagKey 在每个端点显式校验。响应经 ResponseWrapAdvice 包成 {code,msg,data}
@RestController
@RequestMapping("/monitor/diag")
@Public
class DiagController(private val diagnostics: DiagnosticsService) {

    // 自描述入口：列出全部诊断端点
    @GetMapping("/index")
    fun index(@RequestHeader(value = "x-diag-key", required = false) key: String?): Any? {
        diagnostics.assertDiagKey(key)
        val endpoints = listOf(
            endpoint("report", "综合诊断报告(JSON)：实时 CPU%、进程指标(内存/连接池/GC/线程)、Redis 慢查询。排查问题先看这个"),
            endpoint("cpu-profile?seconds=10&top=30", "CPU 采样(JFR ExecutionSample，阻塞 seconds 秒后返回)：方法级自身耗时占比+类/行位置。seconds 1-60"),
            endpoint("realtime", "1 秒窗口实测：真实 CPU%、processCpuLoad、内存、uptime"),
        )
        return DataObj.create(
            linkedMapOf(
                "service" to "qadmin 系统性能诊断接口（Kotlin worker 进程内视角）",
                "usage" to "所有端点都在请求头带 X-Diag-Key:<诊断Key>。endpoints[].path 是相对本入口(index) URL 的同级端点名，把入口 URL 末段 index 替换成该 path 即为完整地址，勿自行猜测 /api 等前缀（前缀随部署而变）。多 worker 部署下请求随机落在某个 worker，响应中的 workerId 标识来源，重复请求可覆盖其他 worker",
                "endpoints" to endpoints,
            ),
        )
    }

    // AI 综合诊断报告
    @GetMapping("/report")
    fun report(@RequestHeader(value = "x-diag-key", required = false) key: String?): Any? {
        diagnostics.assertDiagKey(key)
        return DataObj.create(diagnostics.getAiReport())
    }

    // CPU 采样分析（本进程，JFR）
    @GetMapping("/cpu-profile")
    fun cpuProfile(
        @RequestHeader(value = "x-diag-key", required = false) key: String?,
        @RequestParam(required = false) seconds: String?,
        @RequestParam(required = false) top: String?,
        @RequestParam(required = false) format: String?,
    ): Any? {
        diagnostics.assertDiagKey(key)
        return DataObj.create(diagnostics.runCpuProfile(clamp(seconds, 10, 1, 60), clamp(top, 30, 1, 200), format == "raw"))
    }

    // 实时运行指标(1 秒窗口实测)
    @GetMapping("/realtime")
    fun realtime(@RequestHeader(value = "x-diag-key", required = false) key: String?): Any? {
        diagnostics.assertDiagKey(key)
        return DataObj.create(diagnostics.getRealtimeStats())
    }

    private fun endpoint(path: String, desc: String): Map<String, Any?> = linkedMapOf("path" to path, "desc" to desc)

    // 解析数值入参并夹取范围（parseInt 失败用默认值）
    private fun clamp(v: String?, def: Int, min: Int, max: Int): Int {
        val n = v?.trim()?.takeIf { it.isNotEmpty() }?.toIntOrNull() ?: def
        return minOf(max, maxOf(min, n))
    }
}
