import Vapor

// 定时任务控制器（monitor/job + monitor/jobLog）。端点路径/权限串逐字对齐 NestJS mon_job.controller.ts。
// 固定子路径（list/run/changeStatus/export）先于 :jobId 通配声明。
struct JobController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let job = routes.grouped("monitor", "job")
        job.grouped(RequiresPermissions(["monitor:job:query"])).get("list", use: list)
        job.grouped(RequiresPermissions(["monitor:job:add"]), RepeatSubmit()).post(use: add)
        job.grouped(RequiresPermissions(["monitor:job:edit"]), RepeatSubmit()).put("run", use: run)
        job.grouped(RequiresPermissions(["monitor:job:changeStatus"]), RepeatSubmit()).put("changeStatus", use: changeStatus)
        job.grouped(RequiresPermissions(["monitor:job:edit"]), RepeatSubmit()).put(use: update)
        job.grouped(RequiresPermissions(["monitor:job:query"])).get(":jobId", use: one)
        job.grouped(RequiresPermissions(["monitor:job:remove"])).delete(":jobIds", use: delete)

        let jobLog = routes.grouped("monitor", "jobLog")
        jobLog.grouped(RequiresPermissions(["monitor:job:query"])).get("list", use: logList)
        jobLog.grouped(RequiresPermissions(["monitor:job:remove"])).delete("clean", use: cleanLog)
        jobLog.grouped(RequiresPermissions(["monitor:job:remove"])).delete(":jobLogIds", use: deleteLog)
    }

    func list(_ req: Request) async throws -> PageResponse<MonJobVO> {
        let dto = try req.query.decode(ReqMonJobList.self)
        let (rows, total) = try await JobService.list(req.sql, dto)
        return PageResponse(rows: rows, total: total)
    }

    func one(_ req: Request) async throws -> OptionalDataResponse<MonJobVO> {
        guard let jobId = req.parameters.get("jobId", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await JobService.findById(req.sql, jobId: jobId))
    }

    func add(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddMonJob.self)
        try await JobService.shared.addOrUpdate(req.sql, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func update(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddMonJob.self)
        guard dto.jobId != nil else { throw apiError("参数错误") }
        try await JobService.shared.addOrUpdate(req.sql, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func run(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqMonJobRun.self)
        try await JobService.shared.once(req.application, jobId: dto.jobId)
        return OkResponse()
    }

    func changeStatus(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqMonJobChangeStatus.self)
        try await JobService.shared.changeStatus(req.sql, jobId: dto.jobId, status: dto.status, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func delete(_ req: Request) async throws -> OkResponse {
        guard let raw = req.parameters.get("jobIds") else { throw apiError("参数错误") }
        let jobIds = raw.split(separator: ",").compactMap { Int($0) }
        try await JobService.shared.delete(req.sql, jobIds: jobIds)
        return OkResponse()
    }

    func logList(_ req: Request) async throws -> PageResponse<MonJobLogVO> {
        let dto = try req.query.decode(ReqMonJobLogList.self)
        let (rows, total) = try await JobService.logList(req.sql, dto)
        return PageResponse(rows: rows, total: total)
    }

    func cleanLog(_ req: Request) async throws -> OkResponse {
        try await JobService.shared.cleanJobLog(req.sql)
        return OkResponse()
    }

    func deleteLog(_ req: Request) async throws -> OkResponse {
        guard let raw = req.parameters.get("jobLogIds") else { throw apiError("参数错误") }
        let ids = raw.split(separator: ",").compactMap { Int($0) }
        try await JobService.shared.deleteJobLog(req.sql, jobLogIds: ids)
        return OkResponse()
    }
}
