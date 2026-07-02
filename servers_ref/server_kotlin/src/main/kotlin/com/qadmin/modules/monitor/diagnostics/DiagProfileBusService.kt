package com.qadmin.modules.monitor.diagnostics

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.shared.RedisKeys
import com.qadmin.shared.WorkerRegistry
import jakarta.annotation.PostConstruct
import jakarta.annotation.PreDestroy
import org.slf4j.LoggerFactory
import org.springframework.data.redis.connection.Message
import org.springframework.data.redis.connection.MessageListener
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.data.redis.listener.ChannelTopic
import org.springframework.data.redis.listener.RedisMessageListenerContainer
import org.springframework.stereotype.Service
import java.security.SecureRandom

// CPU 采样跨 worker 指令总线（对齐 NestJS MonDiagProfileBusService / server_java DiagProfileBusService / server_py mon_diag_profile_bus）
// 启动订阅 qadmin:diag:profile:cmd，收到指令(targets 含本 workerId)就本地采样并把结果写 result key（TTL 兜底）。
// 发起方(cpu-profile 带 worker 参数)发布指令后轮询 result key 取回；不带 worker 则直接采本进程。
// 与 config:refresh 不同(那是单向广播无回包)，这里是请求-应答(result key + 轮询)，故独立起 MessageListenerContainer 订阅。
@Service
class DiagProfileBusService(
    private val redis: StringRedisTemplate,
    private val mapper: ObjectMapper,
    private val diagnostics: DiagnosticsService,
    private val workerRegistry: WorkerRegistry,
) : MessageListener {

    private val log = LoggerFactory.getLogger(javaClass)
    private val random = SecureRandom()
    private var container: RedisMessageListenerContainer? = null

    // 起一个独立监听容器订阅 cmd channel（复用 StringRedisTemplate 的连接工厂）
    @PostConstruct
    fun subscribe() {
        container = RedisMessageListenerContainer().apply {
            setConnectionFactory(redis.requiredConnectionFactory)
            afterPropertiesSet()
            start()
            addMessageListener(this@DiagProfileBusService, ChannelTopic(RedisKeys.DIAG_PROFILE_CMD_CHANNEL))
        }
        log.info("[diagnostics] CPU 采样指令总线已订阅")
    }

    @PreDestroy
    fun unsubscribe() {
        val c = container ?: return
        runCatching {
            c.stop()
            c.destroy()
        }.onFailure { log.warn("[diagnostics] 采样总线关闭失败", it) }
        container = null
    }

    // 收到 cmd channel 消息：异常打全堆栈不冒泡到监听线程
    override fun onMessage(message: Message, pattern: ByteArray?) {
        runCatching { handleCommand(String(message.body)) }
            .onFailure { log.error("[diagnostics] 处理采样指令失败", it) }
    }

    // 处理一条采样指令：仅当 targets 含本 worker 才采样，采完写 result key
    private fun handleCommand(body: String) {
        val cmd = mapper.readValue(body, Map::class.java)
        val targets = cmd["targets"] as? List<*> ?: return
        if (!targets.contains(workerRegistry.workerId)) return
        val seconds = clamp(cmd["seconds"], 10, 1, 60)
        val top = clamp(cmd["top"], 30, 1, 200)
        val raw = cmd["raw"] == true
        val requestId = cmd["requestId"].toString()
        val result = profileLocalSafe(seconds, top, raw)
        runCatching {
            redis.opsForValue().set(
                RedisKeys.diagProfileResult(requestId, workerRegistry.workerId),
                mapper.writeValueAsString(result),
                RedisKeys.TTL_DIAG_PROFILE_RESULT,
            )
        }.onFailure { log.warn("[diagnostics] 采样结果写回失败 requestId={}", requestId, it) }
    }

    // 本地安全采样：异常不抛出，包成错误结构返回（写回 result 供发起方感知）
    private fun profileLocalSafe(seconds: Int, top: Int, raw: Boolean): Map<String, Any?> =
        runCatching { diagnostics.runCpuProfile(seconds, top, raw) }
            .getOrElse { e ->
                log.error("[diagnostics] 本地采样失败", e)
                linkedMapOf(
                    "workerId" to workerRegistry.workerId,
                    "lang" to "kotlin",
                    "pid" to ProcessHandle.current().pid(),
                    "error" to (e.message ?: "采样失败"),
                )
            }

    // 在线 worker 列表（供采样目标选择）
    fun listWorkers(): List<Map<String, Any?>> = workerRegistry.getWorkerList()

    // 派发采样：无 target 采本进程；target=all 广播全部可采 worker；指定单个则总线点对点
    fun dispatch(target: String?, seconds: Int, top: Int, raw: Boolean): Any? {
        if (target.isNullOrEmpty()) return diagnostics.runCpuProfile(seconds, top, raw)

        val workers = workerRegistry.getWorkerList()

        if (target == "all") {
            val profileable = workers.filter { PROFILEABLE_LANGS.contains(it["lang"].toString()) }
            val requestId = "${workerRegistry.workerId}_${randomHex(8)}"
            if (profileable.isNotEmpty()) {
                publishCommand(requestId, profileable.map { it["id"].toString() }, seconds, top, raw)
            }
            val results = workers.map { w ->
                val wid = w["id"].toString()
                val lang = w["lang"].toString()
                if (PROFILEABLE_LANGS.contains(lang)) {
                    awaitResult(requestId, wid, seconds)
                } else {
                    linkedMapOf("workerId" to wid, "lang" to lang, "error" to "$lang 暂不支持采样")
                }
            }
            return linkedMapOf("results" to results)
        }

        val targetWorker = workers.firstOrNull { it["id"].toString() == target }
            ?: return linkedMapOf("workerId" to target, "error" to "worker 不在线")
        val lang = targetWorker["lang"].toString()
        if (!PROFILEABLE_LANGS.contains(lang)) {
            return linkedMapOf("workerId" to target, "lang" to lang, "error" to "$lang 暂不支持采样")
        }
        val requestId = "${workerRegistry.workerId}_${randomHex(8)}"
        publishCommand(requestId, listOf(target), seconds, top, raw)
        return awaitResult(requestId, target, seconds)
    }

    // 发布采样指令（载荷字段与 NestJS/java/py 逐字一致）
    private fun publishCommand(requestId: String, targets: List<String>, seconds: Int, top: Int, raw: Boolean) {
        val cmd = linkedMapOf<String, Any?>(
            "requestId" to requestId,
            "targets" to targets,
            "seconds" to seconds,
            "top" to top,
            "raw" to raw,
            "wid" to workerRegistry.workerId,
        )
        runCatching { redis.convertAndSend(RedisKeys.DIAG_PROFILE_CMD_CHANNEL, mapper.writeValueAsString(cmd)) }
            .onFailure { log.warn("[diagnostics] 发布采样指令失败 requestId={}", requestId, it) }
    }

    // 轮询取回某 worker 的采样结果（取到即删；超时返回未响应）
    private fun awaitResult(requestId: String, workerId: String, seconds: Int): Any? {
        val key = RedisKeys.diagProfileResult(requestId, workerId)
        val deadline = System.currentTimeMillis() + seconds * 1000L + 10000L
        while (System.currentTimeMillis() < deadline) {
            val json = redis.opsForValue().get(key)
            if (json != null) {
                redis.delete(key)
                return runCatching { mapper.readValue(json, Map::class.java) }
                    .getOrElse {
                        log.warn("[diagnostics] 解析采样结果失败 requestId={} workerId={}", requestId, workerId, it)
                        return errResult(workerId)
                    }
            }
            try {
                Thread.sleep(250)
            } catch (e: InterruptedException) {
                Thread.currentThread().interrupt()
                break
            }
        }
        return errResult(workerId)
    }

    private fun errResult(workerId: String): Map<String, Any?> =
        linkedMapOf("workerId" to workerId, "error" to "worker 未响应（可能离线、繁忙或不支持采样）")

    // 解析数值入参并夹取范围
    private fun clamp(v: Any?, def: Int, min: Int, max: Int): Int {
        val n = when (v) {
            is Number -> v.toInt()
            null -> def
            else -> v.toString().toIntOrNull() ?: def
        }
        return minOf(max, maxOf(min, n))
    }

    private fun randomHex(bytes: Int): String {
        val buf = ByteArray(bytes)
        random.nextBytes(buf)
        return buf.joinToString("") { "%02x".format(it) }
    }

    companion object {
        // 支持 CPU 采样的语言（kotlin/java 用 JFR、nestjs V8 inspector、python cProfile、go pprof、rust）；其余 worker 返回"暂不支持"
        private val PROFILEABLE_LANGS = setOf("kotlin", "java", "python", "nestjs", "go", "rust")
    }
}
