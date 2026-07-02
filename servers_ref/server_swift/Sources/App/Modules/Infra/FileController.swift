import Vapor

// 文件管理控制器（薄壳）。路由顺序：config/* 与 list/download 等具体段须在裸 :ids 删除前注册。
// 端点/权限串逐字对齐 NestJS file.controller.ts / PHP routes.php。
struct FileController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("infra", "file")
        // 上传：JWT 即可 + infra:file:add（对齐 NestJS）
        group.grouped(RequiresPermissions(["infra:file:add"])).on(.POST, "upload", body: .collect(maxSize: "20mb"), use: upload)
        // 下载：登录 + infra:file:query（防匿名按自增 id 枚举下载 IDOR）
        group.grouped(RequiresPermissions(["infra:file:query"])).get("download", ":id", use: download)

        // 存储配置（须在文件通用路由前声明）
        group.grouped(RequiresPermissions(["infra:file-config:query"])).get("config", "list", use: configList)
        group.grouped(RequiresPermissions(["infra:file-config:add"])).post("config", use: addConfig)
        group.grouped(RequiresPermissions(["infra:file-config:edit"])).put("config", use: updateConfig)
        group.grouped(RequiresPermissions(["infra:file-config:edit"])).put("config", ":id", "master", use: setMaster)
        group.grouped(RequiresPermissions(["infra:file-config:remove"])).delete("config", ":ids", use: deleteConfig)

        // 文件
        group.grouped(RequiresPermissions(["infra:file:query"])).get("list", use: list)
        group.grouped(RequiresPermissions(["infra:file:remove"])).delete(":ids", use: delete)
    }

    // 上传文件：multipart form-data，字段名 file。响应 data:{ id, name, url, size }
    func upload(_ req: Request) async throws -> DataResponse<UploadResultVO> {
        struct UploadForm: Content {
            var file: File
        }
        let form = try req.content.decode(UploadForm.self)
        var fileData = form.file.data
        let bytes = fileData.readBytes(length: fileData.readableBytes) ?? []
        let result = try await FileService.shared.upload(
            req,
            originalName: form.file.filename,
            content: bytes,
            mime: form.file.contentType?.serialize() ?? "application/octet-stream",
            size: bytes.count
        )
        return DataResponse(result)
    }

    // 下载文件：直接写字节，不走 envelope；Content-Disposition 文件名 encodeURIComponent
    func download(_ req: Request) async throws -> Response {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        let result = try await FileService.shared.getContent(req, id: id)
        let type = result.type.isEmpty ? "application/octet-stream" : result.type
        let res = Response(status: .ok)
        res.headers.replaceOrAdd(name: .contentType, value: type)
        res.headers.replaceOrAdd(name: .contentDisposition, value: "attachment; filename=\"\(FileController.encodeUriComponent(result.name))\"")
        res.body = .init(data: Data(result.content))
        return res
    }

    // ========== 存储配置 ==========

    func configList(_ req: Request) async throws -> PageResponse<InfraFileConfigVO> {
        let dto = try req.query.decode(ReqInfraFileConfigList.self)
        let (rows, total) = try await FileService.shared.configList(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func addConfig(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqInfraFileConfig.self)
        try FileController.validateStorage(dto.storage)
        try await FileService.shared.addConfig(req, dto)
        return OkResponse()
    }

    func updateConfig(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqInfraFileConfig.self)
        try FileController.validateStorage(dto.storage)
        try await FileService.shared.updateConfig(req, dto)
        return OkResponse()
    }

    func setMaster(_ req: Request) async throws -> OkResponse {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        try await FileService.shared.setMaster(req, id: id)
        return OkResponse()
    }

    func deleteConfig(_ req: Request) async throws -> OkResponse {
        try await FileService.shared.deleteConfig(req, ids: parseIds(req, "ids"))
        return OkResponse()
    }

    // ========== 文件 ==========

    func list(_ req: Request) async throws -> PageResponse<InfraFileVO> {
        let dto = try req.query.decode(ReqInfraFileList.self)
        let (rows, total) = try await FileService.shared.fileList(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func delete(_ req: Request) async throws -> OkResponse {
        try await FileService.shared.deleteFile(req, ids: parseIds(req, "ids"))
        return OkResponse()
    }

    // 存储类型白名单（对齐 NestJS @IsIn(['local','s3','ftp','sftp'])）
    private static func validateStorage(_ storage: String) throws {
        if !["local", "s3", "ftp", "sftp"].contains(storage) {
            throw apiError("不支持的存储类型: \(storage)")
        }
    }

    // 复刻 JS encodeURIComponent：不转义 A-Za-z0-9 与 - _ . ! ~ * ' ( )
    private static func encodeUriComponent(_ str: String) -> String {
        var allowed = CharacterSet.alphanumerics
        allowed.insert(charactersIn: "-_.!~*'()")
        return str.addingPercentEncoding(withAllowedCharacters: allowed) ?? str
    }
}
