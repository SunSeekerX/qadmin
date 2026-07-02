import Vapor

// ClickHouse 管理控制器（monitor/clickhouse）。端点路径/权限串逐字对齐 NestJS mon_clickhouse.controller.ts。
// 弱依赖：CH 未配置/不可用时基础查询 503 降级，不阻塞其他模块。
// schema-snapshot 已真实现；schema-diff/execute-ddl 为 knownGap，返回不支持说明（人工执行 DDL）。
struct MonClickHouseController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let ch = routes.grouped("monitor", "clickhouse")
        let read = ch.grouped(RequiresPermissions(["monitor:clickhouse:list"]))
        let ddl = ch.grouped(RequiresPermissions(["monitor:clickhouse:ddl"]))
        read.get("tables", use: getTables)
        read.get("columns", ":tableName", use: getColumns)
        read.get("data", ":tableName", use: getTableData)
        read.get("create-sql", ":tableName", use: getCreateSql)
        read.get("ddl-content", use: getDdlContent)
        read.get("schema-snapshot", use: getSchemaSnapshot)
        read.get("schema-diff", use: getSchemaDiff)
        ddl.post("execute-ddl", use: executeDdl)
    }

    func getTables(_ req: Request) async throws -> DataResponse<[AnyCodable]> {
        DataResponse(try await MonClickHouseService.shared.getTables(req.client))
    }

    func getColumns(_ req: Request) async throws -> DataResponse<[AnyCodable]> {
        guard let t = req.parameters.get("tableName") else { throw apiError("参数错误") }
        return DataResponse(try await MonClickHouseService.shared.getColumns(req.client, tableName: t))
    }

    func getTableData(_ req: Request) async throws -> DataResponse<MonTableDataVO> {
        guard let t = req.parameters.get("tableName") else { throw apiError("参数错误") }
        let dto = try req.query.decode(ReqChTableData.self)
        return DataResponse(try await MonClickHouseService.shared.getTableData(req.client, tableName: t, dto: dto))
    }

    func getCreateSql(_ req: Request) async throws -> DataResponse<MonCreateSqlVO> {
        guard let t = req.parameters.get("tableName") else { throw apiError("参数错误") }
        return DataResponse(try await MonClickHouseService.shared.getCreateSql(req.client, tableName: t))
    }

    func getDdlContent(_ req: Request) async throws -> DataResponse<ChDdlContentVO> {
        DataResponse(try MonClickHouseService.shared.getDdlContent())
    }

    func getSchemaSnapshot(_ req: Request) async throws -> DataResponse<AnyCodable> {
        DataResponse(try await MonClickHouseService.shared.getSchemaSnapshot(req.client))
    }

    func getSchemaDiff(_ req: Request) async throws -> DataResponse<AnyCodable> {
        DataResponse(MonClickHouseService.shared.notSupported("schema-diff"))
    }

    func executeDdl(_ req: Request) async throws -> DataResponse<AnyCodable> {
        DataResponse(MonClickHouseService.shared.notSupported("execute-ddl"))
    }
}
