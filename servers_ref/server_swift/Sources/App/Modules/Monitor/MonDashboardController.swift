import Vapor

// 仪表盘控制器（monitor/dashboard）。端点路径/权限串逐字对齐 NestJS mon_dashboard.controller.ts。
// 返回 MySQL/Redis/CH 状态、主机/磁盘/进程信息，属敏感运行面，挂 monitor:dashboard:query。
// 逐子系统容错降级：单个子系统采集异常不拖垮整盘，打印堆栈暴露失败项（对齐 NestJS safe()）。
struct MonDashboardController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        routes.grouped("monitor", "dashboard")
            .grouped(RequiresPermissions(["monitor:dashboard:query"]))
            .get(use: getAll)
    }

    func getAll(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let server = ServerService.shared
        let redis = req.application.redis
        let sql = req.sql

        let cpu = await safe(req, "cpu") { AnyCodable(try toDict(await server.getCpu())) } fallback: { AnyCodable([String: Any]()) }
        let mem = safeSync(req, "mem") { AnyCodable(try toDict(server.getMem())) } fallback: { AnyCodable([String: Any]()) }
        let sys = safeSync(req, "sys") { AnyCodable(try toDict(server.getSys())) } fallback: { AnyCodable([String: Any]()) }
        let sysFiles = safeSync(req, "sysFiles") { AnyCodable(try server.getSysFiles().map { try toDict($0) }) } fallback: { AnyCodable([Any]()) }
        let node = safeSync(req, "node") { AnyCodable(try toDict(server.getNode())) } fallback: { AnyCodable([String: Any]()) }
        let mysql = await safe(req, "mysql") { AnyCodable(try toDict(try await MonDashboardService.getMysqlStatus(sql))) } fallback: { AnyCodable([String: Any]()) }
        let redisInfo = await safe(req, "redis") { AnyCodable(try toDict(try await MonDashboardService.getRedisInfo(redis))) }
            fallback: { AnyCodable(["info": [String: Any](), "commandStats": [Any](), "dbSize": 0] as [String: Any]) }
        let clickhouse = await safe(req, "clickhouse") { AnyCodable(try toDict(await MonClickHouseService.shared.getOverview(req.client))) }
            fallback: { AnyCodable(["connected": false, "version": "", "database": "", "uptime": "", "tableCount": 0, "totalRows": 0, "totalBytes": 0, "topTables": [Any]()] as [String: Any]) }
        // process 指标本端未采集（V8/事件循环专属，见 openDecisions）；cluster = 跨语言 worker 聚合
        let cluster = await safe(req, "cluster") { AnyCodable(try toDict(try await WorkerQueryService.allWorkerMetrics(redis))) }
            fallback: { AnyCodable(["workers": [Any](), "metrics": [String: Any](), "slots": [String: Any]()] as [String: Any]) }

        let serverBlock: [String: Any] = [
            "cpu": cpu.value, "mem": mem.value, "sys": sys.value, "sysFiles": sysFiles.value, "node": node.value,
        ]
        let result: [String: Any] = [
            "server": serverBlock,
            "mysql": mysql.value,
            "redis": redisInfo.value,
            "clickhouse": clickhouse.value,
            "process": [String: Any](),
            "cluster": cluster.value,
        ]
        return DataResponse(AnyCodable(result))
    }

    // 逐子系统容错（async）
    private func safe(_ req: Request, _ label: String, _ fn: () async throws -> AnyCodable, fallback: () -> AnyCodable) async -> AnyCodable {
        do { return try await fn() }
        catch { req.logger.report(error: error); req.logger.warning("[dashboard] \(label) 采集失败"); return fallback() }
    }

    // 逐子系统容错（sync）
    private func safeSync(_ req: Request, _ label: String, _ fn: () throws -> AnyCodable, fallback: () -> AnyCodable) -> AnyCodable {
        do { return try fn() }
        catch { req.logger.report(error: error); req.logger.warning("[dashboard] \(label) 采集失败"); return fallback() }
    }
}

// Encodable → [String: Any] / 经 JSON 中转（保持字段名，供 AnyCodable 聚合透传）
func toDict<T: Encodable>(_ value: T) throws -> [String: Any] {
    let encoder = JSONEncoder()
    encoder.dateEncodingStrategy = .iso8601
    let data = try encoder.encode(value)
    return (try JSONSerialization.jsonObject(with: data) as? [String: Any]) ?? [:]
}
