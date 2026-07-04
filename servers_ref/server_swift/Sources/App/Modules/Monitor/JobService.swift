import Foundation
import Redis
import SQLKit
import Vapor

// 定时任务服务（CRUD + cron 调度）。逐字对齐 NestJS mon_job.service.ts / Go job_service.go。
// 表 sys_job（任务定义） + mon_job_log（调度日志）。raw SQL，显式列别名。
//
// 调度：后台 Task 每 60s tick，到点的启用任务抢分钟桶锁（qadmin:lock:cron:{jobId}:{bucket} SET NX PX90s），
// 跨后端恰好执行一次；本端未注册该 handler 则跳过让给他端。内置 'demo' handler（纯演示）。
final class JobService: @unchecked Sendable {
    static let shared = JobService()

    // handler 注册表：invoke_target(命名 key) -> 执行函数。各后端各自实现同名 handler
    private var handlers: [String: () async throws -> Void] = [:]
    private let handlersLock = NSLock()

    private var schedulerTask: Task<Void, Never>?
    private weak var app: Application?

    // misfire 补偿最多回溯 7 天，防 lastTick 损坏导致海量空转（对齐 Go jobMaxBackfillMins）
    private static let maxBackfillMinutes = 7 * 24 * 60

    private init() {
        // 内置 demo handler（移植 NestJS JobService demo，纯演示无副作用）
        handlers["demo"] = {
            Logger(label: "Job").info("demo 定时任务执行 \(utcNowString())")
            try await Task.sleep(nanoseconds: 10 * 1_000_000_000)
        }
    }

    // 注册命名 handler（启动装配期调用）
    func registerHandler(_ name: String, _ fn: @escaping () async throws -> Void) {
        handlersLock.lock(); defer { handlersLock.unlock() }
        handlers[name] = fn
    }

    private func getHandler(_ name: String) -> (() async throws -> Void)? {
        handlersLock.lock(); defer { handlersLock.unlock() }
        return handlers[name]
    }

    private func hasHandler(_ name: String) -> Bool {
        handlersLock.lock(); defer { handlersLock.unlock() }
        return handlers[name] != nil
    }

    // ========== 调度循环 ==========

    func startScheduler(_ app: Application) {
        self.app = app
        schedulerTask = Task { [weak self] in
            // 对齐到下一分钟边界（缩小与 NestJS @Cron 触发偏差）
            let now = Date().timeIntervalSince1970
            let waitSec = 60.0 - now.truncatingRemainder(dividingBy: 60.0)
            try? await Task.sleep(nanoseconds: UInt64(waitSec * 1_000_000_000))
            while !Task.isCancelled {
                guard let self, let app = self.app else { return }
                await self.safeTick(app)
                try? await Task.sleep(nanoseconds: 60 * 1_000_000_000)
            }
        }
        app.logger.info("[Job] 定时任务调度已启动")
    }

    func stopScheduler() {
        schedulerTask?.cancel()
        schedulerTask = nil
    }

    private func safeTick(_ app: Application) async {
        do { try await tick(app) }
        catch { app.logger.report(error: error) }
    }

    // 每分钟一次：到点的启用任务抢分布式锁，跨后端恰好执行一次
    private func tick(_ app: Application) async throws {
        let currentMinute = Int(Date().timeIntervalSince1970) / 60
        let jobs = try await schedJobs(app.sql)
        for job in jobs {
            let buckets = try await dueMinuteBuckets(app, jobId: job.jobId, expr: job.cronExpression,
                                                     currentMinute: currentMinute, misfirePolicy: misfireOrDefault(job.misfirePolicy))
            if buckets.isEmpty { continue }
            guard hasHandler(job.invokeTarget ?? "") else { continue } // 本端未实现，交给他端
            for bucket in buckets {
                // 锁 key = qadmin:lock:cron:{jobId}:{minuteBucket}，SET NX PX90000，不释放靠 TTL 过期
                let acquired = try await acquireLock(app, key: RedisKeys.cronWindowLock(job.jobId, bucket),
                                                     ttlMs: RedisKeyTTL.cronWindowLockMs)
                if !acquired { continue }
                // 抢到锁后分离执行：长任务不阻塞本轮 tick 其余任务（对齐 Go goroutine / NestJS setImmediate）
                let captured = job
                Task { await self.runJob(app, job: captured) }
            }
            // 本端 lastTick 推进（misfire 补偿基准，按语言分桶）
            _ = try? await app.redis.set(RedisKey(RedisKeys.cronLastTickMinute(job.jobId)), to: String(currentMinute)).get()
        }
    }

    // SET key token NX PX ttl —— 抢到返回 true（对齐 NestJS DistributedLockService.tryAcquire）
    private func acquireLock(_ app: Application, key: String, ttlMs: Int) async throws -> Bool {
        let token = UUID().uuidString
        let result = try await app.redis.set(RedisKey(key), to: token, onCondition: .keyDoesNotExist,
                                              expiration: .milliseconds(ttlMs)).get()
        if case .ok = result { return true }
        return false
    }

    // 返回本轮应执行的 minute buckets（对齐 NestJS dueMinuteBuckets / Go dueMinuteBuckets）
    // 3=放弃执行仅当前分钟；2=补最近一个漏跑；1=补齐上轮 tick 后所有漏跑窗口
    private func dueMinuteBuckets(_ app: Application, jobId: Int, expr: String, currentMinute: Int, misfirePolicy: String) async throws -> [Int] {
        let expr5 = CronMatch.normalize(expr)
        let storedRaw = try await app.redis.get(RedisKey(RedisKeys.cronLastTickMinute(jobId)), as: String.self).get()
        let lastTick = storedRaw.flatMap { Int($0) }
        var startMinute = currentMinute
        if let lastTick {
            startMinute = max(lastTick + 1, 0)
            let floor = currentMinute - JobService.maxBackfillMinutes
            if startMinute < floor { startMinute = floor } // 安全边界：lastTick 损坏/长期停机时限制回溯量
        }
        var missed: [Int] = []
        if startMinute < currentMinute {
            for bucket in startMinute..<currentMinute {
                if CronMatch.matchesMinute(expr5, at: Date(timeIntervalSince1970: TimeInterval(bucket * 60 + 59))) {
                    missed.append(bucket)
                }
            }
        }
        let currentDue = CronMatch.matchesMinute(expr5, at: Date(timeIntervalSince1970: TimeInterval(currentMinute * 60 + 59)))
        switch misfirePolicy {
        case "1":
            return currentDue ? missed + [currentMinute] : missed
        case "2":
            if let last = missed.last { return [last] }
            return currentDue ? [currentMinute] : []
        default: // "3"
            return currentDue ? [currentMinute] : []
        }
    }

    // 执行任务并记录调度日志（对齐 NestJS runJob / Go runJob）
    // 返回 false 表示因禁止并发被运行锁跳过（不视为执行）
    @discardableResult
    private func runJob(_ app: Application, job: MonJobSchedRow) async -> Bool {
        guard let handler = getHandler(job.invokeTarget ?? "") else { return false }
        var message = "执行成功"
        var status = "0"
        var exceptionInfo = ""
        var ran = true
        do {
            if job.concurrent == "1" {
                // 禁止并发：抢运行锁，正在运行则跳过（执行完后释放，对齐 Go withLock）
                let runKey = RedisKeys.cronRunLock(job.jobId)
                let acquired = try await acquireLock(app, key: runKey, ttlMs: RedisKeyTTL.cronRunLockMs)
                if !acquired { return false }
                do {
                    try await handler()
                    _ = try? await app.redis.delete([RedisKey(runKey)]).get()
                } catch {
                    _ = try? await app.redis.delete([RedisKey(runKey)]).get()
                    throw error
                }
            } else {
                try await handler()
            }
        } catch {
            app.logger.report(error: error)
            message = "执行失败了"
            exceptionInfo = "\(error)"
            status = "1"
            ran = true
        }
        await addJobLog(app.sql, jobName: job.jobName, jobGroup: job.jobGroup,
                        invokeTarget: job.invokeTarget ?? "", message: message, status: status, exceptionInfo: exceptionInfo)
        return ran
    }

    // 立即执行一次（手动触发，不抢分钟桶锁；禁止并发仍受运行锁约束）
    func once(_ app: Application, jobId: Int) async throws {
        guard let job = try await schedJob(app.sql, jobId: jobId) else { throw apiError("任务不存在") }
        guard hasHandler(job.invokeTarget ?? "") else { throw apiError("该任务的 handler 未注册，无法执行") }
        let executed = await runJob(app, job: job)
        if !executed { throw apiError("任务仍在运行，已按禁止并发策略跳过") }
    }

    // ========== CRUD（sys_job） ==========

    static func list(_ sql: SQLDatabase, _ dto: ReqMonJobList) async throws -> (rows: [MonJobVO], total: Int) {
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let jobName = dto.jobName, !jobName.isEmpty { whereFrag += " AND job_name LIKE \(bind: "%\(jobName)%")" }
        if let jobGroup = dto.jobGroup, !jobGroup.isEmpty { whereFrag += " AND job_group = \(bind: jobGroup)" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_job"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT job_id AS jobId, job_name AS jobName, job_group AS jobGroup, invoke_target AS invokeTarget,
                   cron_expression AS cronExpression, misfire_policy AS misfirePolicy, concurrent, status,
                   tenant_scope AS tenantScope, create_by AS createBy, create_time AS createTime,
                   update_by AS updateBy, update_time AS updateTime, remark
            FROM sys_job
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: MonJobVO.self)
        return (rows, total)
    }

    static func findById(_ sql: SQLDatabase, jobId: Int) async throws -> MonJobVO? {
        let query: SQLQueryString = """
            SELECT job_id AS jobId, job_name AS jobName, job_group AS jobGroup, invoke_target AS invokeTarget,
                   cron_expression AS cronExpression, misfire_policy AS misfirePolicy, concurrent, status,
                   tenant_scope AS tenantScope, create_by AS createBy, create_time AS createTime,
                   update_by AS updateBy, update_time AS updateTime, remark
            FROM sys_job WHERE job_id = \(bind: jobId) LIMIT 1
            """
        return try await sql.raw(query).first(decoding: MonJobVO.self)
    }

    // 启用任务精简行（调度循环用，status='0'）
    private func schedJobs(_ sql: SQLDatabase) async throws -> [MonJobSchedRow] {
        let query: SQLQueryString = """
            SELECT job_id AS jobId, job_name AS jobName, job_group AS jobGroup, invoke_target AS invokeTarget,
                   cron_expression AS cronExpression, misfire_policy AS misfirePolicy, concurrent, status,
                   tenant_scope AS tenantScope
            FROM sys_job WHERE status = '0'
            """
        return try await sql.raw(query).all(decoding: MonJobSchedRow.self)
    }

    private func schedJob(_ sql: SQLDatabase, jobId: Int) async throws -> MonJobSchedRow? {
        let query: SQLQueryString = """
            SELECT job_id AS jobId, job_name AS jobName, job_group AS jobGroup, invoke_target AS invokeTarget,
                   cron_expression AS cronExpression, misfire_policy AS misfirePolicy, concurrent, status,
                   tenant_scope AS tenantScope
            FROM sys_job WHERE job_id = \(bind: jobId) LIMIT 1
            """
        return try await sql.raw(query).first(decoding: MonJobSchedRow.self)
    }

    // 新增/编辑（带 jobId 为编辑）。invoke_target 必须是已注册 handler（对齐 NestJS analysisinvokeTarget）
    func addOrUpdate(_ sql: SQLDatabase, _ dto: ReqAddMonJob, operatorName: String) async throws {
        if !hasHandler(dto.invokeTarget) { throw apiError("调用目标未注册: \(dto.invokeTarget)") }
        let now = utcNowString()
        let jobGroup = dto.jobGroup ?? "DEFAULT"
        let misfirePolicy = dto.misfirePolicy ?? "3"
        let concurrent = dto.concurrent ?? "1"
        let status = dto.status ?? "0"
        let tenantScope = dto.tenantScope ?? "0"
        if let jobId = dto.jobId {
            guard try await JobService.findById(sql, jobId: jobId) != nil else { throw apiError("任务不存在") }
            var update: SQLQueryString = """
                UPDATE sys_job SET job_name = \(bind: dto.jobName), job_group = \(bind: jobGroup),
                       invoke_target = \(bind: dto.invokeTarget), cron_expression = \(bind: dto.cronExpression),
                       misfire_policy = \(bind: misfirePolicy), concurrent = \(bind: concurrent),
                       status = \(bind: status), tenant_scope = \(bind: tenantScope),
                       update_by = \(bind: operatorName), update_time = \(bind: now)
                """
            if let remark = dto.remark { update += ", remark = \(bind: remark)" }
            update += " WHERE job_id = \(bind: jobId)"
            _ = try await sql.raw(update).all()
        } else {
            let insert: SQLQueryString = """
                INSERT INTO sys_job (job_name, job_group, invoke_target, cron_expression, misfire_policy,
                                     concurrent, status, tenant_scope, create_by, update_by, create_time, update_time, remark)
                VALUES (\(bind: dto.jobName), \(bind: jobGroup), \(bind: dto.invokeTarget), \(bind: dto.cronExpression),
                        \(bind: misfirePolicy), \(bind: concurrent), \(bind: status), \(bind: tenantScope),
                        \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: dto.remark ?? ""))
                """
            _ = try await sql.raw(insert).all()
        }
    }

    func delete(_ sql: SQLDatabase, jobIds: [Int]) async throws {
        if jobIds.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM sys_job WHERE job_id IN ("
        del += SqlUtil.inList(jobIds)
        del += ")"
        _ = try await sql.raw(del).all()
    }

    // 更改状态（仅持久化，下一次 tick 自动按新状态调度）
    func changeStatus(_ sql: SQLDatabase, jobId: Int, status: String, operatorName: String) async throws {
        let now = utcNowString()
        let update: SQLQueryString = """
            UPDATE sys_job SET status = \(bind: status), update_by = \(bind: operatorName), update_time = \(bind: now)
            WHERE job_id = \(bind: jobId)
            """
        _ = try await sql.raw(update).all()
    }

    // ========== 调度日志（mon_job_log） ==========

    func addJobLog(_ sql: SQLDatabase, jobName: String, jobGroup: String, invokeTarget: String,
                   message: String, status: String, exceptionInfo: String) async {
        let now = utcNowString()
        let insert: SQLQueryString = """
            INSERT INTO mon_job_log (job_name, job_group, invoke_target, job_message, status, exception_info, create_time)
            VALUES (\(bind: jobName), \(bind: jobGroup), \(bind: invokeTarget), \(bind: message),
                    \(bind: status), \(bind: exceptionInfo), \(bind: now))
            """
        do { _ = try await sql.raw(insert).all() }
        catch { Logger(label: "Job").error("写调度日志失败: \(error)") }
    }

    static func logList(_ sql: SQLDatabase, _ dto: ReqMonJobLogList) async throws -> (rows: [MonJobLogVO], total: Int) {
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let jobName = dto.jobName, !jobName.isEmpty { whereFrag += " AND job_name LIKE \(bind: "%\(jobName)%")" }
        if let jobGroup = dto.jobGroup, !jobGroup.isEmpty { whereFrag += " AND job_group = \(bind: jobGroup)" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }
        if let begin = dto.params?.beginTime, let utc = BizTime.beginToUtc(begin) { whereFrag += " AND create_time >= \(bind: utc)" }
        if let end = dto.params?.endTime, let utc = BizTime.endToUtc(end) { whereFrag += " AND create_time <= \(bind: utc)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM mon_job_log"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT job_log_id AS jobLogId, job_name AS jobName, job_group AS jobGroup, invoke_target AS invokeTarget,
                   job_message AS jobMessage, status, exception_info AS exceptionInfo, create_time AS createTime
            FROM mon_job_log
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: MonJobLogVO.self)
        return (rows, total)
    }

    func deleteJobLog(_ sql: SQLDatabase, jobLogIds: [Int]) async throws {
        if jobLogIds.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM mon_job_log WHERE job_log_id IN ("
        del += SqlUtil.inList(jobLogIds)
        del += ")"
        _ = try await sql.raw(del).all()
    }

    func cleanJobLog(_ sql: SQLDatabase) async throws {
        _ = try await sql.raw("DELETE FROM mon_job_log").all()
    }
}

private func misfireOrDefault(_ p: String) -> String {
    p.isEmpty ? "3" : p
}

// Vapor 生命周期：启动起调度循环，关停取消
struct JobSchedulerLifecycle: LifecycleHandler {
    func didBoot(_ application: Application) throws {
        JobService.shared.startScheduler(application)
    }

    func shutdown(_ application: Application) {
        JobService.shared.stopScheduler()
    }
}
