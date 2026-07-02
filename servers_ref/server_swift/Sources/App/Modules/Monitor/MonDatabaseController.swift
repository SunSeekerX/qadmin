import Vapor

// 数据库浏览控制器（monitor/database）。端点路径逐字对齐 NestJS mon_database.controller.ts。
// 全库读（含凭据表），全端点锁超管 RequiresRoles('admin')。
struct MonDatabaseController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let db = routes.grouped("monitor", "database").grouped(RequiresRoles(["admin"]))
        db.get("tables", use: getTables)
        db.get("columns", ":tableName", use: getColumns)
        db.get("indexes", ":tableName", use: getIndexes)
        db.get("data", ":tableName", use: getData)
        db.get("create-sql", ":tableName", use: getCreateSql)
    }

    func getTables(_ req: Request) async throws -> DataResponse<[AnyCodable]> {
        DataResponse(try await MonDatabaseService.getTables(req.sql))
    }

    func getColumns(_ req: Request) async throws -> DataResponse<[AnyCodable]> {
        guard let t = req.parameters.get("tableName") else { throw apiError("参数错误") }
        return DataResponse(try await MonDatabaseService.getColumns(req.sql, tableName: t))
    }

    func getIndexes(_ req: Request) async throws -> DataResponse<[AnyCodable]> {
        guard let t = req.parameters.get("tableName") else { throw apiError("参数错误") }
        return DataResponse(try await MonDatabaseService.getIndexes(req.sql, tableName: t))
    }

    func getData(_ req: Request) async throws -> DataResponse<MonTableDataVO> {
        guard let t = req.parameters.get("tableName") else { throw apiError("参数错误") }
        let dto = try req.query.decode(ReqMonTableData.self)
        return DataResponse(try await MonDatabaseService.getTableData(req.sql, tableName: t, dto: dto))
    }

    func getCreateSql(_ req: Request) async throws -> DataResponse<MonCreateSqlVO> {
        guard let t = req.parameters.get("tableName") else { throw apiError("参数错误") }
        return DataResponse(try await MonDatabaseService.getCreateSql(req.sql, tableName: t))
    }
}
