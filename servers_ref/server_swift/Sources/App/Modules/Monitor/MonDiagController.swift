import Vapor

// AI 诊断控制器（monitor/diag/*）：持 diag key 免登录访问。Key 走请求头 X-Diag-Key。
// 公开通道默认关闭（MON_DIAG_PUBLIC_ENABLED=true 才开），未开时 404；已开但 Key 无效/未配置时 401。
// 端点路径逐字对齐 NestJS mon_diag.controller.ts；本控制器不挂 JWTGuard（在 routes 中挂公开组）。
struct MonDiagController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let diag = routes.grouped("monitor", "diag")
        diag.get("index", use: index)
        diag.get("report", use: report)
        diag.get("cpu-profile", use: cpuProfile)
        diag.get("realtime", use: realtime)
    }

    func index(_ req: Request) async throws -> DataResponse<AnyCodable> {
        try await MonDiagnosticsService.assertDiagKey(req.sql, key: req.headers.first(name: "x-diag-key"), lang: req.requestLang)
        let body: [String: Any] = [
            "service": "qadmin 系统性能诊断接口（Swift worker 进程内视角）",
            "usage": "所有端点都在请求头带 X-Diag-Key:<诊断Key>。Swift 后端不支持 CPU 采样，cpu-profile 返回不支持说明",
            "endpoints": [
                ["path": "report", "desc": "综合诊断报告(JSON)：实时进程 CPU%/内存、Redis 慢查询"],
                ["path": "realtime", "desc": "1 秒窗口实测进程 CPU%/内存"],
            ],
        ]
        return DataResponse(AnyCodable(body))
    }

    func report(_ req: Request) async throws -> DataResponse<AiReportVO> {
        try await MonDiagnosticsService.assertDiagKey(req.sql, key: req.headers.first(name: "x-diag-key"), lang: req.requestLang)
        return DataResponse(await MonDiagnosticsService.getAiReport(req.application.redis))
    }

    func cpuProfile(_ req: Request) async throws -> DataResponse<AnyCodable> {
        try await MonDiagnosticsService.assertDiagKey(req.sql, key: req.headers.first(name: "x-diag-key"), lang: req.requestLang)
        // Swift 本端不支持采样（对齐 PROFILEABLE_LANGS 排除 swift）
        return DataResponse(MonDiagnosticsService.cpuProfileUnsupported())
    }

    func realtime(_ req: Request) async throws -> DataResponse<RealtimeStatsVO> {
        try await MonDiagnosticsService.assertDiagKey(req.sql, key: req.headers.first(name: "x-diag-key"), lang: req.requestLang)
        return DataResponse(await MonDiagnosticsService.getRealtimeStats())
    }
}
