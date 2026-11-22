package com.qadmin.shared

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.config.AppProps
import org.slf4j.LoggerFactory
import org.springframework.boot.context.event.ApplicationReadyEvent
import org.springframework.context.event.EventListener
import org.springframework.scheduling.annotation.Scheduled
import org.springframework.stereotype.Component
import java.net.URI
import java.net.URLEncoder
import java.net.http.HttpClient
import java.net.http.HttpRequest
import java.net.http.HttpResponse
import java.nio.charset.StandardCharsets
import java.time.Duration

// CH(统计/分析)不可用：查询失败/超时抛出。对齐 NestJS ClickHouseUnavailableException —— 由 GlobalExceptionHandler
// 映射为真实 HTTP 503，让监控/前端按状态码识别失败，不伪装成 200/空/0。
class ClickHouseUnavailableException(msg: String = "统计数据暂不可用，请稍后重试") : RuntimeException(msg)

// 共享 ClickHouse 客户端（对齐 NestJS src/shared/clickhouse.service.ts）。
// 走 ClickHouse HTTP 接口(8123) + FORMAT JSONEachRow，用 JDK 内置 java.net.http.HttpClient，零 native 依赖。
// 弱依赖：启动探活失败不阻塞启动(CH 仅分析库，随时可丢)，后台 30s 重试探活直到成功；
// 未就绪期间 query/command 快速抛 ClickHouseUnavailableException（与运行中 CH 故障同一错误形态）；
// 运行中瞬时失败不回翻 available（HTTP 每请求独立，CH 恢复后自动通，已有读超时降级）[对齐 NestJS 决策 2026-06-05]。
@Component
class ClickHouseClient(
    private val props: AppProps,
    private val mapper: ObjectMapper,
) {
    private val log = LoggerFactory.getLogger(javaClass)

    // 统计读查询超时：CH 仅用于分析(可丢)，故障/过载时快速失败降级
    private val readTimeout: Duration = Duration.ofSeconds(8)
    // 写入超时：批量 INSERT 用，CH 故障时快速失败让调用方回填 buffer
    private val writeTimeout: Duration = Duration.ofSeconds(10)
    // 探活超时：启动期/后台重试都用 5s 快速判定，不让 CH 故障拖慢启动
    private val probeTimeout: Duration = Duration.ofSeconds(5)

    @Volatile
    private var available = false

    private val cfg get() = props.clickhouse

    private val http: HttpClient = HttpClient.newBuilder()
        .connectTimeout(Duration.ofSeconds(5))
        .build()

    fun isAvailable(): Boolean = available

    // 启动后探活一次（非阻塞启动）；失败则由下面 @Scheduled 后台每 30s 重试
    @EventListener(ApplicationReadyEvent::class)
    fun onReady() {
        probe()
        if (!available) log.warn("ClickHouse 暂不可用, 服务继续启动, 后台 30s 间隔重试探活")
    }

    // 后台重试探活：仅在未就绪时尝试（available 单向翻转，运行中瞬时失败不回退）
    @Scheduled(fixedDelay = 30_000, initialDelay = 30_000)
    fun retryProbe() {
        if (!available) probe()
    }

    // 探活：SELECT 1 成功即置 available
    private fun probe() {
        try {
            execRaw("SELECT 1", emptyMap(), probeTimeout, withFormat = true)
            available = true
            log.info("ClickHouse 连接成功")
        } catch (e: Exception) {
            log.error("ClickHouse 探活失败: ${e.message}", e)
        }
    }

    // 查询，返回 List<Map>。失败/超时统一记堆栈并抛 ClickHouseUnavailableException（对齐 NestJS query()）。
    fun query(sql: String, params: Map<String, Any?> = emptyMap()): List<Map<String, Any?>> {
        if (!available) throw ClickHouseUnavailableException()
        val body = try {
            execRaw(sql, params, readTimeout, withFormat = true)
        } catch (e: Exception) {
            log.error("ClickHouse 查询失败: ${sql.take(200)}", e)
            throw ClickHouseUnavailableException()
        }
        return parseJsonEachRow(body)
    }

    // 执行 DDL / 无返回值命令（对齐 NestJS command()）。失败抛原始异常（execute-ddl 内部按语句捕获）。
    fun command(sql: String) {
        if (!available) throw ClickHouseUnavailableException()
        execRaw(sql, emptyMap(), readTimeout, withFormat = false)
    }

    fun frontendCommand(sql: String, params: Map<String, Any?>) {
        if (!available) throw ClickHouseUnavailableException()
        execRaw(sql, params, readTimeout, withFormat = false)
    }

    // 批量写入：body = "INSERT INTO <table> FORMAT JSONEachRow\n<行1>\n<行2>..."（对齐 NestJS insert()）。
    // CH 不可用/写入失败抛原始异常，由调用方（flush）捕获后回填 buffer 不丢；空列表直接返回。
    fun insert(table: String, rows: List<Map<String, Any?>>) {
        if (rows.isEmpty()) return
        if (!available) throw ClickHouseUnavailableException()
        val sb = StringBuilder("INSERT INTO ").append(table).append(" FORMAT JSONEachRow\n")
        for (row in rows) sb.append(mapper.writeValueAsString(row)).append('\n')
        execRaw(sb.toString(), emptyMap(), writeTimeout, withFormat = false)
    }

    // 发送 HTTP POST，SQL 在 body。withFormat=true 时设 default_format=JSONEachRow。
    // 参数化：CH HTTP 用 ?param_<name>=value，SQL 内用 {name:Type} 占位（对齐 NestJS query_params）。
    private fun execRaw(sql: String, params: Map<String, Any?>, timeout: Duration, withFormat: Boolean): String {
        val qs = StringBuilder()
        qs.append("database=").append(enc(cfg.database))
        if (withFormat) qs.append("&default_format=JSONEachRow")
        for ((k, v) in params) {
            if (v == null) continue
            qs.append("&param_").append(enc(k)).append("=").append(enc(v.toString()))
        }

        val uri = URI.create(joinUrl(cfg.url, qs.toString()))
        val builder = HttpRequest.newBuilder(uri)
            .timeout(timeout)
            .header("Content-Type", "text/plain; charset=utf-8")
            .POST(HttpRequest.BodyPublishers.ofString(sql, StandardCharsets.UTF_8))
        if (cfg.user.isNotEmpty()) builder.header("X-ClickHouse-User", cfg.user)
        if (cfg.password.isNotEmpty()) builder.header("X-ClickHouse-Key", cfg.password)

        val resp = http.send(builder.build(), HttpResponse.BodyHandlers.ofString(StandardCharsets.UTF_8))
        if (resp.statusCode() !in 200..299) {
            throw RuntimeException("ClickHouse HTTP ${resp.statusCode()}: ${resp.body().take(500)}")
        }
        return resp.body()
    }

    // 解析 JSONEachRow：每行一个 JSON 对象（换行分隔），空行跳过
    private fun parseJsonEachRow(body: String): List<Map<String, Any?>> {
        if (body.isBlank()) return emptyList()
        val result = ArrayList<Map<String, Any?>>()
        for (line in body.split('\n')) {
            val trimmed = line.trim()
            if (trimmed.isEmpty()) continue
            @Suppress("UNCHECKED_CAST")
            result.add(mapper.readValue(trimmed, LinkedHashMap::class.java) as Map<String, Any?>)
        }
        return result
    }

    private fun enc(s: String): String = URLEncoder.encode(s, StandardCharsets.UTF_8)

    // url 末尾 / 与 query 拼接
    private fun joinUrl(base: String, query: String): String {
        val b = base.trimEnd('/')
        return "$b/?$query"
    }
}
