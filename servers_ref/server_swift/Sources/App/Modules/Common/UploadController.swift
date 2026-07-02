import Vapor

// 通用文件上传控制器（common/upload + common/uploads）。逐字对齐 NestJS modules/common/upload.controller.ts。
// 登录即可访问（全局 JWT 守卫，无具体权限串），故注册在 protected 组。
// 落盘走 LocalUpload（用户态本地上传，不进 infra file 管理表），返回 /upload 前缀路径。
// 重要：NestJS Multer 的 fileSize 是「单文件」限制，由 LocalUpload.validate 逐文件强制 20MB。
// body.collect(maxSize) 是「整次请求」的内存收集上限，不能等同单文件限制——单文件端点放宽到容纳 multipart 边界开销，
// 数组端点放宽到容纳 20 个文件（20×20MB + 开销），否则会比 NestJS 更早误拒。
struct UploadController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("common")
        // 单文件字段 file：请求体上限留余量（单文件 20MB + 边界开销）
        group.on(.POST, "upload", body: .collect(maxSize: "24mb"), use: uploadFile)
        // 数组字段 files（最多 20 个，每个 20MB）：请求体上限须容纳整批
        group.on(.POST, "uploads", body: .collect(maxSize: "420mb"), use: uploadFiles)
    }

    // 单文件：返回 data:{ fileName, originalname, mimetype, size }
    func uploadFile(_ req: Request) async throws -> DataResponse<UploadVO> {
        struct Form: Content { var file: File }
        let form = try req.content.decode(Form.self)
        return DataResponse(try saveOne(form.file))
    }

    // 数组文件：返回 data:[{ fileName, originalname, mimetype, size }]
    func uploadFiles(_ req: Request) async throws -> DataResponse<[UploadVO]> {
        struct Form: Content { var files: [File] }
        let form = try req.content.decode(Form.self)
        if form.files.count > 20 { throw apiError("一次最多上传 20 个文件") }
        return DataResponse(try form.files.map { try saveOne($0) })
    }

    // 单个文件落盘：白名单校验 + 写盘，返回 VO
    private func saveOne(_ file: File) throws -> UploadVO {
        var data = file.data
        let bytes = data.readBytes(length: data.readableBytes) ?? []
        let mime = file.contentType?.serialize() ?? "application/octet-stream"
        try LocalUpload.validate(originalName: file.filename, size: bytes.count)
        let fileName = try LocalUpload.save(content: bytes, originalName: file.filename, mime: mime)
        return UploadVO(fileName: fileName, originalname: file.filename, mimetype: mime, size: bytes.count)
    }
}

// 上传结果（对齐 NestJS { fileName, originalname, mimetype, size }）
struct UploadVO: Content {
    var fileName: String
    var originalname: String
    var mimetype: String
    var size: Int
}
