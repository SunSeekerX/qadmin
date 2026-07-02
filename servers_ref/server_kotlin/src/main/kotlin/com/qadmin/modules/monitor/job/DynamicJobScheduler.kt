package com.qadmin.modules.monitor.job

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.qadmin.common.ApiException
import com.qadmin.common.LoginUser
import com.qadmin.common.TimeUtil
import com.qadmin.common.UserContext
import com.qadmin.config.AppProps
import com.qadmin.modules.system.tenant.TenantService
import com.qadmin.shared.DistributedLock
import com.qadmin.shared.RedisKeys
import org.slf4j.LoggerFactory
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.scheduling.annotation.Scheduled
import org.springframework.scheduling.support.CronExpression
import org.springframework.stereotype.Component
import java.time.Duration
import java.time.Instant
import java.time.LocalDateTime
import java.time.ZoneOffset
import java.time.ZonedDateTime

// 动态定时任务调度器（方案A，Kotlin 接管全部 cron，作后台主力）。
// [人工决策-2026-06-14 04:46:46] 全端从 Bull 改分布式锁调度：动态 job 表任务用分钟粒度调度，
// invoke_target 语义 = 命名 handler key（各后端注册同名 JobHandler）。
// 每分钟 @Scheduled tick：查 status='0' 的 job，用 cron 判断本分钟是否应执行，
// 到点的任务抢 cronJobLock(jobId, unixMinute)（SET NX PX 90s），相同字面量保证全集群每分钟每任务只跑一次。
// 抢到锁不续租/不释放，靠 90s 自然过期防同分钟重复。app.disableCron 为 true 时整体跳过。
// misfire 补偿（对齐 NestJS dueMinuteBuckets）：lastTickMinute 存 Redis 记录本端上次 tick 分钟，
// misfirePolicy=1 补跑全部漏跑窗口，=2 仅补最近一个，=3 放弃补偿（默认）。
@Component
class DynamicJobScheduler(
    private val jobMapper: JobMapper,
    private val jobLogMapper: JobLogMapper,
    private val distributedLock: DistributedLock,
    private val redis: StringRedisTemplate,
    private val tenantService: TenantService,
    private val appProps: AppProps,
    handlers: List<JobHandler>,
) {
    private val log = LoggerFactory.getLogger(javaClass)

    // invoke_target(key) -> handler
    private val handlerMap: Map<String, JobHandler> = handlers.associateBy { it.name() }

    // 保存任务前校验 invoke_target 是否为本端已注册 handler（对齐 NestJS analysisInvokeTarget / PHP assertHandler）
    fun assertHandler(invokeTarget: String?) {
        val key = invokeTarget?.trim().orEmpty()
        if (key.isEmpty() || !handlerMap.containsKey(key)) {
            throw ApiException("调用目标无效：未注册的任务 handler '$key'（可用: ${handlerMap.keys.sorted().joinToString(",")}）", 500)
        }
    }

    // 分钟锁 TTL：固定 90s（方案A），不续租不释放，靠过期防同分钟重复
    private val minuteLockTtl: Duration = Duration.ofSeconds(90)
    // 运行锁 TTL：1 小时（concurrent='1' 禁并发时跨实例互斥；对齐 NestJS RUN_LOCK_TTL_MS=3_600_000）
    private val runLockTtl: Duration = Duration.ofHours(1)

    // 每分钟整点触发一次（秒位为 0），扫描全部启用任务
    @Scheduled(cron = "0 * * * * *")
    fun tick() {
        if (appProps.disableCron) return
        val now = System.currentTimeMillis()
        val currentMinute = now / 60000
        val jobs = runCatching {
            jobMapper.selectList(QueryWrapper<JobEntity>().eq("status", "0"))
        }.getOrElse { e ->
            e.printStackTrace()
            log.error("[DynamicJobScheduler] 查询任务列表失败", e)
            return
        }
        for (job in jobs) {
            val jobId = job.jobId ?: continue
            val dueBuckets = dueMinuteBuckets(jobId, job.cronExpression, currentMinute, job.misfirePolicy ?: "3")
            // lastTickMinute 每个被处理的任务都要推进（含本端无 handler 的情况），对齐 NestJS 在 job 循环内无条件更新
            redis.opsForValue().set(RedisKeys.cronLastTickMinute(jobId), currentMinute.toString())
            if (dueBuckets.isEmpty()) continue
            if (!handlerMap.containsKey(job.invokeTarget?.trim().orEmpty())) continue // 本端未注册，交给有该 handler 的后端
            for (bucket in dueBuckets) {
                // 窗口锁：SET NX PX90s，全端每分钟每任务只跑一次
                if (distributedLock.tryAcquire(RedisKeys.cronJobLock(jobId, bucket), minuteLockTtl) == null) continue
                dispatch(job)
            }
        }
    }

    // 分发执行（对齐 NestJS runJob 分支顺序）：tenant_scope='1' 优先直接遍历执行(不走运行锁)；
    // 否则 concurrent='1' 走分布式运行锁禁并发；再否则允许并发异步执行。
    private fun dispatch(job: JobEntity) {
        if (job.tenantScope == "1") {
            invokeAndLog(job)
        } else if (job.concurrent == "1") {
            // 禁止并发：用分布式运行锁，拿不到说明上一轮仍在运行，对齐 NestJS withLock 拿不到返回 null
            val ran = distributedLock.withLock(RedisKeys.cronRunLock(job.jobId!!), runLockTtl) { invokeAndLog(job) }
            if (ran == null) log.debug("[DynamicJobScheduler] 任务仍在运行，按禁止并发策略跳过 jobId={}", job.jobId)
        } else {
            // 允许并发：异步执行，对齐 NestJS setImmediate + tenantContext.runIgnore。
            // 包 try/catch：虚拟线程创建失败（如资源耗尽）不得逃逸 tick 循环中断其余任务，转同步执行兜底保证审计日志落库。
            try {
                Thread.startVirtualThread { invokeAndLog(job) }
            } catch (e: Throwable) {
                e.printStackTrace()
                log.error("[DynamicJobScheduler] 异步线程创建失败，转同步执行 jobId=${job.jobId}", e)
                invokeAndLog(job)
            }
        }
    }

    // 立即执行一次（用户手动触发，不抢窗口锁、不判 cron；对齐 NestJS once → runJob 同一分发顺序）
    fun runOnce(job: JobEntity): Boolean {
        if (appProps.disableCron) throw ApiException("定时任务已禁用", 500)
        if (job.tenantScope == "1") {
            invokeAndLog(job)
        } else if (job.concurrent == "1") {
            // concurrent='1' 手动触发也检查运行锁
            val ran = distributedLock.withLock(RedisKeys.cronRunLock(job.jobId!!), runLockTtl) { invokeAndLog(job) }
            if (ran == null) return false
        } else {
            invokeAndLog(job)
        }
        return true
    }

    // 返回本轮应执行的 minute bucket 列表（对齐 NestJS dueMinuteBuckets）：
    // 3=仅当前分钟；2=漏跑取最近一个；1=补全所有漏跑
    private fun dueMinuteBuckets(jobId: Int, cron: String?, currentMinute: Long, misfirePolicy: String): List<Long> {
        val springCron = normalizeCron(cron) ?: return emptyList()
        val stored = redis.opsForValue().get(RedisKeys.cronLastTickMinute(jobId))
        val lastTickMinute = stored?.toLongOrNull()
        val startMinute = if (lastTickMinute == null) currentMinute else maxOf(lastTickMinute + 1, 0L)
        val missed = mutableListOf<Long>()
        for (bucket in startMinute until currentMinute) {
            if (isDueAt(springCron, bucket)) missed.add(bucket)
        }
        val currentDue = isDueAt(springCron, currentMinute)
        return when (misfirePolicy) {
            "1" -> missed + if (currentDue) listOf(currentMinute) else emptyList()
            "2" -> if (missed.isNotEmpty()) listOf(missed.last()) else if (currentDue) listOf(currentMinute) else emptyList()
            else -> if (currentDue) listOf(currentMinute) else emptyList()
        }
    }

    // 判断该 cron 在指定分钟（unixMinute）内是否有触发点（对齐 NestJS isDueAt）
    private fun isDueAt(springCron: String, unixMinute: Long): Boolean {
        return runCatching {
            val expr = CronExpression.parse(springCron)
            val startOfMinute = ZonedDateTime.ofInstant(Instant.ofEpochSecond(unixMinute * 60), TimeUtil.BIZ_ZONE)
            val next = expr.next(startOfMinute.minusNanos(1)) ?: return@runCatching false
            !next.isAfter(startOfMinute.plusSeconds(59))
        }.getOrElse { e ->
            e.printStackTrace()
            log.error("[DynamicJobScheduler] cron 解析失败 cron={}", springCron, e)
            false
        }
    }

    // 执行 handler（含 tenant_scope 分发）并写 job_log（成功 status='0'，失败 status='1' + 完整堆栈）
    // 对齐 NestJS runJob：tenant_scope='1' 时遍历全部租户 ID，设好 UserContext 再执行，SQL 拦截器自动加 tenant_id 过滤
    private fun invokeAndLog(job: JobEntity) {
        val started = System.currentTimeMillis()
        try {
            val key = job.invokeTarget?.trim().orEmpty()
            val handler = handlerMap[key] ?: throw ApiException("未注册的任务 handler: $key", 500)
            if (job.tenantScope == "1") {
                // 按租户遍历执行：每次迭代合成一个最小化 LoginUser 把 tenantId 注入 ThreadLocal，
                // SQL 拦截器（TenantLineConfig）读 UserContext.get().tenantId 自动追加 WHERE tenant_id=?
                val tenantIds = tenantService.getTenantIdList()
                for (tenantId in tenantIds) {
                    val syntheticUser = LoginUser(userId = 0, tenantId = tenantId, sessionId = null, token = "")
                    UserContext.set(syntheticUser)
                    try {
                        handler.execute()
                    } finally {
                        UserContext.clear()
                    }
                }
            } else {
                // 系统级（忽略租户）：无登录上下文，TenantLineConfig.ignoreTable 返回 true，不追加过滤
                handler.execute()
            }
            val cost = System.currentTimeMillis() - started
            writeLog(job, "执行成功，耗时 ${cost}ms", "0", "")
            log.debug("[DynamicJobScheduler] 任务执行成功 jobId={} cost={}ms", job.jobId, cost)
        } catch (e: Throwable) {
            e.printStackTrace()
            writeLog(job, "执行失败", "1", e.stackTraceToString())
            log.error("[DynamicJobScheduler] 任务执行失败 jobId=${job.jobId} invokeTarget=${job.invokeTarget}", e)
        }
    }

    private fun writeLog(job: JobEntity, message: String, status: String, exceptionInfo: String) {
        runCatching {
            val jobLog = JobLogEntity()
            jobLog.jobName = job.jobName
            jobLog.jobGroup = job.jobGroup
            jobLog.invokeTarget = job.invokeTarget
            jobLog.jobMessage = message.take(MAX_MESSAGE_LEN)
            jobLog.status = status
            jobLog.exceptionInfo = exceptionInfo.take(MAX_EXCEPTION_LEN)
            jobLog.createTime = LocalDateTime.now(ZoneOffset.UTC)
            jobLogMapper.insert(jobLog)
        }.onFailure {
            it.printStackTrace()
            log.error("[DynamicJobScheduler] 写 job_log 失败 jobId=${job.jobId}", it)
        }
    }

    // Quartz 风格 cron(6/7 段) -> Spring CronExpression(6 段)。7 段去年份；5 段补秒位；'?' 换 '*'。
    private fun normalizeCron(cron: String?): String? {
        if (cron.isNullOrBlank()) return null
        val parts = cron.trim().split(Regex("\\s+")).map { if (it == "?") "*" else it }
        return when (parts.size) {
            7 -> parts.subList(0, 6).joinToString(" ")
            6 -> parts.joinToString(" ")
            5 -> "0 " + parts.joinToString(" ")
            else -> null
        }
    }

    companion object {
        private const val MAX_EXCEPTION_LEN = 2000
        private const val MAX_MESSAGE_LEN = 500
    }
}

