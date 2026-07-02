import Vapor

// 代码生成控制器（薄壳）。端点路径/权限串逐字对齐 NestJS gen.controller.ts / PHP routes.php。
// 路由顺序敏感：静态/前缀段须先于 catch-all :tableId，否则 list、db/list 被吞。
struct GenController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("tool", "gen")
        group.grouped(RequiresPermissions(["tool:gen:list"])).get("list", use: list)
        group.grouped(RequiresPermissions(["tool:gen:list"])).get("db", "list", use: dbList)
        group.grouped(RequiresPermissions(["tool:gen:preview"])).get("preview", ":tableId", use: preview)
        group.grouped(RequiresPermissions(["tool:gen:code"])).get("genCode", ":tableName", use: genCode)
        group.grouped(RequiresPermissions(["tool:gen:code"])).get("batchGenCode", use: batchGenCode)
        group.grouped(RequiresPermissions(["tool:gen:edit"])).get("synchDb", ":tableName", use: synchDb)
        group.grouped(RequiresPermissions(["tool:gen:import"])).post("importTable", use: importTable)
        group.grouped(RequiresPermissions(["tool:gen:edit"])).put(use: update)
        group.grouped(RequiresPermissions(["tool:gen:remove"])).delete(":tableIds", use: delete)
        // catch-all 详情路由最后注册
        group.grouped(RequiresPermissions(["tool:gen:query"])).get(":tableId", use: getInfo)
    }

    // 已导入的生成表分页
    func list(_ req: Request) async throws -> PageResponse<GenTableVO> {
        let dto = try req.query.decode(ReqGenTableList.self)
        let (rows, total) = try await GenService.list(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    // 数据库待导入表分页
    func dbList(_ req: Request) async throws -> PageResponse<DbTableVO> {
        let dto = try req.query.decode(ReqDbTableList.self)
        let (rows, total) = try await GenService.listDbTables(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    // 预览生成代码：data:{ 相对路径: 源码 }
    func preview(_ req: Request) async throws -> DataResponse<AnyCodable> {
        guard let tableId = req.parameters.get("tableId", as: Int.self) else { throw apiError("参数错误") }
        let files = try await GenService.preview(req, tableId: tableId)
        var map: [String: Any] = [:]
        for file in files { map[file.path] = file.content }
        return DataResponse(AnyCodable(map))
    }

    // 生成代码到磁盘：data:{ path }
    func genCode(_ req: Request) async throws -> DataResponse<GenPathVO> {
        guard let tableName = req.parameters.get("tableName") else { throw apiError("参数错误") }
        let path = try await GenService.genCode(req, tableName: tableName)
        return DataResponse(GenPathVO(path: path))
    }

    // 批量生成代码打包 zip 下载（tables=a,b 查询参数）。直接写字节，不走 envelope
    func batchGenCode(_ req: Request) async throws -> Response {
        let tables = (req.query[String.self, at: "tables"] ?? "").split(separator: ",").map(String.init).filter { !$0.isEmpty }
        let bytes = try await GenService.batchGenCode(req, tableNames: tables)
        let res = Response(status: .ok)
        res.headers.replaceOrAdd(name: .contentType, value: "application/zip")
        res.headers.replaceOrAdd(name: .contentDisposition, value: "attachment; filename=\"qadmin.zip\"")
        res.body = .init(data: Data(bytes))
        return res
    }

    // 同步数据库结构
    func synchDb(_ req: Request) async throws -> OkResponse {
        guard let tableName = req.parameters.get("tableName") else { throw apiError("参数错误") }
        try await GenService.synchDb(req, tableName: tableName)
        return OkResponse()
    }

    // 表 + 字段详情：data:{ info, rows, tables }
    func getInfo(_ req: Request) async throws -> DataResponse<GenInfoVO> {
        guard let tableId = req.parameters.get("tableId", as: Int.self) else { throw apiError("参数错误") }
        let table = try await GenService.getInfo(req, tableId: tableId)
        return DataResponse(GenInfoVO(info: table, rows: table.columns ?? [], tables: []))
    }

    // 导入表（tables=a,b 查询参数）
    func importTable(_ req: Request) async throws -> OkResponse {
        let tables = (req.query[String.self, at: "tables"] ?? "").split(separator: ",").map(String.init).filter { !$0.isEmpty }
        try await GenService.importTables(req, tableNames: tables)
        return OkResponse()
    }

    // 修改生成配置
    func update(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqUpdateGenTable.self)
        try await GenService.update(req, dto)
        return OkResponse()
    }

    // 删除生成配置（tableIds=a,b 路径参数）
    func delete(_ req: Request) async throws -> OkResponse {
        try await GenService.delete(req, tableIds: parseIds(req, "tableIds"))
        return OkResponse()
    }
}
