import Redis
import Vapor

// 代理池控制器（proxy）。端点路径/权限串逐字对齐 NestJS proxy_pool.controller.ts / Go proxy_handler.go。
// 读端点仅登录；写端点按 biz:proxy:add/edit/remove 权限串。固定子路径(group/config/tls-profiles/health-check/stress-test/stats 等)先于 :id 通配声明。
// 仿 NavController：注册在未鉴权组，内部对受保护子路由套 JWTGuard——压测 SSE(stress-test/stream/:taskId) 公开 + ticket 鉴权（对齐 NestJS @Public）。
// 覆盖范围：代理/分组/关联 CRUD、传输/健康检查配置、健康检查/质量检测/历史、TLS 指纹 CRUD+测试、压测(全模式+SSE)、ClickHouse 统计(弱依赖 503)、路由表契约维护。
// knownGap：运行态(route-stats/:id/context-stats swift 不承载转发热路径，返回占位)、socks5+tls 隧道、socks_diag 部分子项（见 ProxyStressService 注释）。
struct ProxyPoolController: RouteCollection {
    let jwt: JWTHelper

    func boot(routes: RoutesBuilder) throws {
        let pub = routes.grouped("proxy")

        // ===== 公开端点：压测 SSE（ticket 鉴权，无 JWT，对齐 NestJS @Public） =====
        pub.get("stress-test", "stream", ":taskId", use: stressTestStream)

        // ===== 受保护端点（登录） =====
        let p = pub.grouped(JWTGuard(jwt: jwt)).grouped(ProxyTenantMiddleware())
        let add = { p.grouped(RequiresPermissions(["biz:proxy:add"])) }
        let edit = { p.grouped(RequiresPermissions(["biz:proxy:edit"])) }
        let remove = { p.grouped(RequiresPermissions(["biz:proxy:remove"])) }

        // ===== 读端点（仅登录） =====
        p.get("init", use: initData)
        p.get("route-stats", use: routeStats)
        p.get("list", use: list)
        p.get("group", "list", use: listGroups)
        p.post("groups", "batch", use: getProxiesGroups)
        p.get("config", "health-check", use: getHealthCheckConfig)
        p.get("config", "transport", use: getTransportConfig)
        p.get("stats", "dashboard", use: statsDashboard)
        p.get("stats", "switch-logs", use: statsSwitchLogs)
        p.get("tls-profiles", "list", use: listTlsProfiles)
        p.get("tls-profiles", ":id", use: getTlsProfile)
        p.get("stress-test", "tasks", use: stressTestTasks)
        p.get("stress-test", "targets", use: stressTestTargets)

        // ===== 写端点（固定子路径，先于 :id） =====
        remove().delete("batch", ":ids", use: deleteMany)
        edit().post("health-check", "all", use: healthCheckAll)
        edit().post("batch-check", use: batchCheckUrls)
        edit().put("config", "health-check", use: updateHealthCheckConfig)
        edit().put("config", "transport", use: updateTransportConfig)
        add().post("group", use: createGroup)
        edit().put("group", ":id", use: updateGroup)
        remove().delete("group", ":id", use: deleteGroup)
        add().post("tls-profiles", use: createTlsProfile)
        edit().put("tls-profiles", ":id", use: updateTlsProfile)
        remove().delete("tls-profiles", ":id", use: deleteTlsProfile)
        edit().post("tls-profiles", "test", use: testTlsProfile)
        edit().post("stress-test", use: stressTestStart)
        edit().post("stress-test", "stop", ":taskId", use: stressTestStop)
        add().post("batch", use: createMany)

        // ===== :id 通配路由（放最后） =====
        p.get(":id", use: getById)
        p.get(":id", "context-stats", use: contextStatsUnavailable)
        add().post(use: create)
        edit().put(":id", use: update)
        remove().delete(":id", use: delete)
        edit().post(":id", "health-check", use: healthCheck)
        edit().post(":id", "quality-check", use: qualityCheck)
        p.get(":id", "health-history", use: getHealthHistory)
        remove().delete(":id", "health-history", use: clearHealthHistory)
        p.get(":id", "groups", use: getProxyGroups)
        edit().put(":id", "groups", use: setProxyGroups)
        p.get(":id", "latency-trend", use: latencyTrend)
        p.get(":id", "context-history", use: contextHistory)
    }

    // ===== 初始化 / 列表 =====

    func initData(_ req: Request) async throws -> DataResponse<AnyCodable> {
        DataResponse(try await ProxyPoolService.getInitData(req.sql))
    }

    func list(_ req: Request) async throws -> PageResponse<ProxyVO> {
        let dto = try req.query.decode(ReqQueryProxy.self)
        let (rows, total) = try await ProxyPoolService.findAll(req.sql, dto)
        return PageResponse(rows: rows, total: total)
    }

    func getById(_ req: Request) async throws -> OptionalDataResponse<ProxyVO> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await ProxyPoolService.findById(req.sql, id: id))
    }

    // ===== 代理 CRUD =====

    func create(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let dto = try req.content.decode(ReqCreateProxy.self)
        let id = try await ProxyPoolService.create(req, dto, operatorName: try await req.operatorName())
        return DataResponse(AnyCodable(["id": id, "message": "创建成功"]))
    }

    func createMany(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let dto = try req.content.decode(ReqBatchCreateProxy.self)
        let r = try await ProxyPoolService.createMany(req, items: dto.items, operatorName: try await req.operatorName())
        let msg = r.failed > 0 ? "已创建 \(r.created) 个，失败 \(r.failed) 个" : "已创建 \(r.created) 个代理"
        return DataResponse(AnyCodable([
            "message": msg, "created": r.created, "failed": r.failed,
            "createdIds": r.createdIds, "errors": r.errors.map { $0.mapValues { $0.value } },
        ]))
    }

    func update(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        let dto = try req.content.decode(ReqUpdateProxy.self)
        try await ProxyPoolService.update(req, id: id, dto, operatorName: try await req.operatorName())
        return DataResponse(AnyCodable(["message": "更新成功"]))
    }

    func delete(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        try await ProxyPoolService.delete(req, id: id)
        return DataResponse(AnyCodable(["message": "删除成功"]))
    }

    func deleteMany(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let ids = parseIds(req, "ids")
        try await ProxyPoolService.deleteMany(req, ids: ids)
        return DataResponse(AnyCodable(["message": "已删除 \(ids.count) 个代理"]))
    }

    // ===== 分组 =====

    func listGroups(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let list = try await ProxyPoolService.findAllGroups(req.sql)
        let rows = list.map { (try? JSONEncoder.iso.encode($0)).flatMap { try? JSONSerialization.jsonObject(with: $0) } as? [String: Any] ?? [:] }
        return DataResponse(AnyCodable(["rows": rows]))
    }

    func createGroup(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let dto = try req.content.decode(ReqCreateProxyGroup.self)
        let id = try await ProxyPoolService.createGroup(req, dto, operatorName: try await req.operatorName())
        return DataResponse(AnyCodable(["id": id, "message": "创建成功"]))
    }

    func updateGroup(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        let dto = try req.content.decode(ReqUpdateProxyGroup.self)
        try await ProxyPoolService.updateGroup(req, id: id, dto, operatorName: try await req.operatorName())
        return DataResponse(AnyCodable(["message": "更新成功"]))
    }

    func deleteGroup(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        try await ProxyPoolService.deleteGroup(req, id: id)
        return DataResponse(AnyCodable(["message": "删除成功"]))
    }

    func getProxyGroups(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        let groupIds = try await ProxyPoolService.getProxyGroupIds(req.sql, proxyId: id)
        return DataResponse(AnyCodable(["groupIds": groupIds]))
    }

    func setProxyGroups(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        let dto = try req.content.decode(ReqSetProxyGroups.self)
        try await ProxyPoolService.setProxyGroups(req, proxyId: id, groupIds: dto.groupIds)
        return DataResponse(AnyCodable(["message": "设置成功"]))
    }

    func getProxiesGroups(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let dto = try req.content.decode(ReqBatchGetProxyGroups.self)
        let map = try await ProxyPoolService.getProxiesGroupIds(req.sql, proxyIds: dto.proxyIds)
        return DataResponse(AnyCodable(map.mapValues { $0 as Any }))
    }

    // ===== 配置 =====

    func getHealthCheckConfig(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let cfg = try await ProxyPoolService.getHealthCheckConfig(req.sql)
        return DataResponse(AnyCodable(["cronEnabled": cfg.cronEnabled]))
    }

    func updateHealthCheckConfig(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let dto = try req.content.decode(ReqUpdateHealthCheckConfig.self)
        let cfg = try await ProxyPoolService.updateHealthCheckConfig(req, cronEnabled: dto.cronEnabled)
        return DataResponse(AnyCodable(["cronEnabled": cfg.cronEnabled]))
    }

    func getTransportConfig(_ req: Request) async throws -> DataResponse<AnyCodable> {
        DataResponse(try await ProxyPoolService.getTransportConfig(req.sql))
    }

    func updateTransportConfig(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let partial = try req.content.decode(AnyCodable.self)
        return DataResponse(try await ProxyPoolService.updateTransportConfig(req, partial: partial))
    }

    // ===== 健康检查 / 质量检测 =====

    func healthCheckAll(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let started = try await ProxyHealthService.tryManualCheckAll(req)
        return DataResponse(AnyCodable(["started": started, "message": started ? "健康检查完成" : "已有健康检查在进行中，请稍后重试"]))
    }

    func healthCheck(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        let r = try await ProxyHealthService.checkProxyById(req, proxyId: id)
        var dict: [String: Any] = ["healthy": r.healthy, "latencyMs": r.latencyMs]
        if let code = r.statusCode { dict["statusCode"] = code }
        if let err = r.error { dict["error"] = err }
        if let reqCtx = r.request { dict["request"] = reqCtx }
        return DataResponse(AnyCodable(dict))
    }

    func qualityCheck(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        return DataResponse(try await ProxyHealthService.checkProxyQuality(req, proxyId: id))
    }

    func batchCheckUrls(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let dto = try req.content.decode(ReqBatchCheckUrls.self)
        if dto.urls.isEmpty { return DataResponse(AnyCodable(["results": [Any](), "truncated": false, "total": 0, "checked": 0])) }
        let truncated = dto.urls.count > 100
        let urls = Array(dto.urls.prefix(100))
        let results = await ProxyHealthService.checkProxyUrls(req, urls: urls)
        return DataResponse(AnyCodable([
            "results": results.map { $0.mapValues { $0.value } },
            "truncated": truncated, "total": dto.urls.count, "checked": urls.count,
        ]))
    }

    func getHealthHistory(_ req: Request) async throws -> DataResponse<[AnyCodable]> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        _ = try await ProxyPoolService.findById(req.sql, id: id)
        return DataResponse(try await ProxyHealthService.getHealthHistory(req.redis, proxyId: id))
    }

    func clearHealthHistory(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        _ = try await ProxyPoolService.findById(req.sql, id: id)
        try await ProxyHealthService.clearHealthHistory(req.redis, proxyId: id)
        return DataResponse(AnyCodable(["message": "已清除"]))
    }

    // ===== TLS 指纹配置 =====

    func listTlsProfiles(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let list = try await TlsFingerprintService.findAll(req.sql)
        let rows = list.map { (try? JSONEncoder.iso.encode($0)).flatMap { try? JSONSerialization.jsonObject(with: $0) } as? [String: Any] ?? [:] }
        return DataResponse(AnyCodable(["rows": rows]))
    }

    func getTlsProfile(_ req: Request) async throws -> OptionalDataResponse<TlsFingerprintProfileVO> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await TlsFingerprintService.findById(req.sql, id: id))
    }

    func createTlsProfile(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let dto = try req.content.decode(ReqCreateTlsProfile.self)
        if dto.name.isEmpty { throw apiError("名称不能为空") }
        let id = try await TlsFingerprintService.create(req, dto)
        return DataResponse(AnyCodable(["id": id, "message": "创建成功"]))
    }

    func updateTlsProfile(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        let dto = try req.content.decode(ReqUpdateTlsProfile.self)
        try await TlsFingerprintService.update(req, id: id, dto)
        return DataResponse(AnyCodable(["message": "更新成功"]))
    }

    func deleteTlsProfile(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        try await TlsFingerprintService.remove(req, id: id)
        return DataResponse(AnyCodable(["message": "删除成功"]))
    }

    // ===== TLS 指纹测试 =====

    func testTlsProfile(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let dto = try req.content.decode(ReqTestTlsProfile.self)
        let result = try await TlsFingerprintService.testProfile(req, host: dto.host, port: dto.port ?? 443, profileId: dto.profileId)
        return DataResponse(result)
    }

    // ===== 压测 =====

    func stressTestStart(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let dto = try req.content.decode(ReqStressTest.self)
        let r = try await ProxyStressService.startTask(req.application, dto)
        return DataResponse(AnyCodable(["taskId": r.taskId, "ticket": r.ticket]))
    }

    // SSE 实时进度（公开 + ticket 鉴权，无 JWT）
    func stressTestStream(_ req: Request) async throws -> Response {
        guard let taskId = req.parameters.get("taskId") else { throw apiError("参数错误") }
        let ticket = try? req.query.get(String.self, at: "ticket")
        return try await ProxyStressService.streamSSE(req, taskId: taskId, ticket: ticket)
    }

    func stressTestStop(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let taskId = req.parameters.get("taskId") else { throw apiError("参数错误") }
        try await ProxyStressService.stopTask(req.application, taskId: taskId)
        return DataResponse(AnyCodable(["message": "已停止"]))
    }

    func stressTestTasks(_ req: Request) async throws -> DataResponse<[AnyCodable]> {
        DataResponse(try await ProxyStressService.listTasks(req.redis))
    }

    func stressTestTargets(_ req: Request) async throws -> DataResponse<[AnyCodable]> {
        DataResponse(ProxyStressService.getPresetTargets())
    }

    // ===== ClickHouse 统计（弱依赖：CH 不可用 → service 抛 503） =====

    func statsDashboard(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let timeRange = (try? req.query.get(String.self, at: "timeRange")) ?? "1h"
        return DataResponse(try await ProxyStatsChService.shared.queryDashboard(req.client, timeRange: timeRange))
    }

    func statsSwitchLogs(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let proxyId = try? req.query.get(Int.self, at: "proxyId")
        let switchSource = try? req.query.get(String.self, at: "switchSource")
        let contextKey = try? req.query.get(String.self, at: "contextKey")
        let pageNum = (try? req.query.get(Int.self, at: "pageNum")) ?? 1
        let pageSize = (try? req.query.get(Int.self, at: "pageSize")) ?? 50
        let result = try await ProxyStatsChService.shared.querySwitchLogs(req.client, proxyId: proxyId, switchSource: switchSource, contextKey: contextKey, limit: pageSize, offset: (pageNum - 1) * pageSize)
        return DataResponse(result)
    }

    func latencyTrend(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        _ = try await ProxyPoolService.findById(req.sql, id: id)
        let timeRange = (try? req.query.get(String.self, at: "timeRange")) ?? "1h"
        let contextKey = try? req.query.get(String.self, at: "contextKey")
        return DataResponse(try await ProxyStatsChService.shared.queryLatencyTrend(req.client, proxyId: id, timeRange: timeRange, contextKey: contextKey))
    }

    func contextHistory(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        _ = try await ProxyPoolService.findById(req.sql, id: id)
        let timeRange = (try? req.query.get(String.self, at: "timeRange")) ?? "1h"
        return DataResponse(try await ProxyStatsChService.shared.queryContextHistory(req.client, proxyId: id, timeRange: timeRange))
    }

    // ===== knownGap：运行态（swift 不承载转发热路径，返回空占位） =====

    // route-stats：本端无内存路由表，返回基础占位（对齐响应字段，size 全 0）
    func routeStats(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let workerId = req.application.workerRegistry?.workerId ?? "swift"
        let version = (try? await req.redis.get(RedisKey(ProxyPoolKeys.routeVersion), as: String.self).get().flatMap { Int($0) }) ?? 0
        return DataResponse(AnyCodable([
            "workerId": workerId, "version": version ?? 0,
            "routeTableSize": 0, "fallbackTableSize": 0, "proxyStatesSize": 0, "contextKeys": [String](),
        ]))
    }

    func contextStatsUnavailable(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        _ = try await ProxyPoolService.findById(req.sql, id: id)
        let workerId = req.application.workerRegistry?.workerId ?? "swift"
        return DataResponse(AnyCodable(["workerId": workerId, "stats": [Any]()]))
    }
}
