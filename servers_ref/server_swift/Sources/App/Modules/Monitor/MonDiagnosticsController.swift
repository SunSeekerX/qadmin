import Vapor

// 性能诊断管理控制器（monitor/diagnostics/*）。JWT + admin 角色。端点路径逐字对齐 NestJS mon_diagnostics.controller.ts。
// cpu-profile 经 dispatch（本端 swift 不支持，指定他端走总线）；realtime/report 进程级实测。
struct MonDiagnosticsController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let diag = routes.grouped("monitor", "diagnostics")
            .grouped(RequiresPermissions(["monitor:diagnostics:list"]))
            .grouped(RequiresRoles(["admin"]))
        diag.get("cpu-profile", use: cpuProfile)
        diag.get("workers", use: workers)
        diag.get("realtime", use: realtime)
        diag.get("report", use: report)
        diag.get("diag-key", use: getDiagKey)
        diag.post("diag-key", "regenerate", use: regenerateDiagKey)
    }

    func cpuProfile(_ req: Request) async throws -> DataResponse<AnyCodable> {
        let sec = clamp(req.query[String.self, at: "seconds"], def: 10, lo: 1, hi: 60)
        let top = clamp(req.query[String.self, at: "top"], def: 30, lo: 1, hi: 200)
        let worker = req.query[String.self, at: "worker"]
        let raw = req.query[String.self, at: "format"] == "raw"
        return DataResponse(try await MonDiagProfileBus.dispatch(req.application.redis, target: worker, seconds: sec, top: top, raw: raw))
    }

    func workers(_ req: Request) async throws -> DataResponse<[WorkerInfoVO]> {
        DataResponse(try await MonDiagProfileBus.listWorkers(req.application.redis))
    }

    func realtime(_ req: Request) async throws -> DataResponse<RealtimeStatsVO> {
        DataResponse(await MonDiagnosticsService.getRealtimeStats())
    }

    func report(_ req: Request) async throws -> DataResponse<AiReportVO> {
        DataResponse(await MonDiagnosticsService.getAiReport(req.application.redis))
    }

    func getDiagKey(_ req: Request) async throws -> DataResponse<DiagKeyVO> {
        DataResponse(DiagKeyVO(key: try await MonDiagnosticsService.getDiagKey(req.sql)))
    }

    func regenerateDiagKey(_ req: Request) async throws -> DataResponse<DiagKeyVO> {
        DataResponse(DiagKeyVO(key: try await MonDiagnosticsService.regenerateDiagKey(req.sql)))
    }
}

// query int 解析 + 上下界裁剪
func clamp(_ raw: String?, def: Int, lo: Int, hi: Int) -> Int {
    let v = raw.flatMap { Int($0) } ?? def
    return min(hi, max(lo, v))
}
