import Foundation
import SQLKit
import Vapor

// 文件服务：可插拔存储（当前 local 完整，s3/ftp/sftp 占位）。逐字对齐 NestJS FileService / PHP FileService。
// 表 file_config（存储配置）+ file（文件记录，表名就是 file）。上传按 yyyy/MM/dd/UUID.ext 生成 key。
// L1 缓存主配置（进程内，配置变更清空）；多端共存时仅清自身进程缓存（与 NestJS 同有此限制）。
final class FileService: @unchecked Sendable {
    static let shared = FileService()
    private init() {}

    // 主配置支持的存储类型（与上传/下载实现一致；当前 Swift 仅 local 可作主用）
    private static let supportedMasterStorages = ["local", "s3", "ftp", "sftp"]
    private static let uploadAllowedExts: Set<String> = [
        "jpg", "jpeg", "png", "gif", "webp", "bmp", "ico",
        "pdf", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "csv", "txt", "zip",
    ]
    static let uploadMaxFileSize = 20 * 1024 * 1024

    private var masterCache: (storage: String, config: StorageConfig, id: Int)?
    private let cacheLock = NSLock()

    private func clearCache() { cacheLock.lock(); masterCache = nil; cacheLock.unlock() }

    private static let fileCols = """
        id, config_id AS configId, name, path, url, type, size,
        create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
        """
    private static let configCols = """
        id, name, storage, config, master, create_by AS createBy, create_time AS createTime,
        update_by AS updateBy, update_time AS updateTime, remark
        """

    // 取主配置：L1 → DB（master='1' LIMIT 1）；无主配置抛错
    func getMasterConfig(_ sql: SQLDatabase) async throws -> (storage: String, config: StorageConfig, id: Int) {
        cacheLock.lock()
        if let cached = masterCache { cacheLock.unlock(); return cached }
        cacheLock.unlock()
        guard let row = try await sql.raw("SELECT id, storage, config FROM file_config WHERE master = \(bind: "1") LIMIT 1").first() else {
            throw apiError("未配置主文件存储，请先在文件配置中设置主配置")
        }
        let id = try row.decode(column: "id", as: Int.self)
        let storage = (try? row.decode(column: "storage", as: String.self)) ?? "local"
        let config = FileService.decodeConfig(try? row.decode(column: "config", as: String.self))
        let result = (storage, config, id)
        cacheLock.lock(); masterCache = result; cacheLock.unlock()
        return result
    }

    // ===== 上传安全：扩展名白名单 + 大小限制 =====

    // 校验上传文件（扩展名白名单 + 大小），不通过抛错。对齐 NestJS uploadFileFilter + UPLOAD_MAX_FILE_SIZE
    static func validateUpload(originalName: String, size: Int) throws {
        if size > uploadMaxFileSize { throw apiError("上传文件超过大小限制(20MB)") }
        let ext = extname(originalName).lowercased()
        let bare = ext.hasPrefix(".") ? String(ext.dropFirst()) : ext
        if !uploadAllowedExts.contains(bare) {
            throw apiError("不支持的上传文件类型: \(bare.isEmpty ? "无扩展名" : "." + bare)")
        }
    }

    // 上传：走主配置，按 日期/UUID.ext 生成 key，落存储 + 记录，返回结果
    func upload(_ req: Request, originalName: String, content: [UInt8], mime: String, size: Int) async throws -> UploadResultVO {
        try FileService.validateUpload(originalName: originalName, size: size)
        let sql = req.sql
        let master = try await getMasterConfig(sql)
        let storage = StorageFactory.create(master.storage, master.config)
        let ext = FileService.extname(originalName)
        let storagePath = "\(FileService.datePrefix())/\(UUID().uuidString)\(ext)"
        let url = try await storage.upload(storagePath, content, mime)
        let now = utcNowString()
        let insert: SQLQueryString = """
            INSERT INTO file (config_id, name, path, url, type, size, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: master.id), \(bind: originalName), \(bind: storagePath), \(bind: url), \(bind: mime),
                    \(bind: size), \(bind: ""), \(bind: ""), \(bind: now), \(bind: now), \(bind: ""))
            """
        _ = try await sql.raw(insert).all()
        let id = try await sql.raw("SELECT LAST_INSERT_ID() AS id").first()?.decode(column: "id", as: Int.self) ?? 0
        return UploadResultVO(id: id, name: originalName, url: url, size: size)
    }

    // 下载内容：按 id 取记录 → 取其存储配置 → 从存储后端读字节
    func getContent(_ req: Request, id: Int) async throws -> (name: String, type: String, content: [UInt8]) {
        let sql = req.sql
        guard let row = try await sql.raw("SELECT name, path, type, config_id AS configId FROM file WHERE id = \(bind: id) LIMIT 1").first() else {
            throw apiError("文件不存在")
        }
        let name = (try? row.decode(column: "name", as: String.self)) ?? ""
        let path = (try? row.decode(column: "path", as: String.self)) ?? ""
        let type = (try? row.decode(column: "type", as: String.self)) ?? ""
        let configId = try row.decode(column: "configId", as: Int.self)
        guard let cfgRow = try await sql.raw("SELECT storage, config FROM file_config WHERE id = \(bind: configId) LIMIT 1").first() else {
            throw apiError("文件存储配置不存在")
        }
        let storageType = (try? cfgRow.decode(column: "storage", as: String.self)) ?? "local"
        let config = FileService.decodeConfig(try? cfgRow.decode(column: "config", as: String.self))
        let content = try await StorageFactory.create(storageType, config).getContent(path)
        return (name, type, content)
    }

    func fileList(_ req: Request, _ dto: ReqInfraFileList) async throws -> (rows: [InfraFileVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let name = dto.name, !name.isEmpty { whereFrag += " AND name LIKE \(bind: "%\(name)%")" }
        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM file"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0
        var rowsQuery: SQLQueryString = SQLQueryString(stringLiteral: "SELECT \(FileService.fileCols) FROM file")
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY id DESC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: InfraFileVO.self)
        return (rows, total)
    }

    // 删除文件：先按各自配置删存储（best-effort），再一条 IN 删记录
    func deleteFile(_ req: Request, ids: [Int]) async throws {
        if ids.isEmpty { return }
        let sql = req.sql
        var rowsQuery: SQLQueryString = "SELECT path, config_id AS configId FROM file WHERE id IN ("
        rowsQuery += SqlUtil.inList(ids)
        rowsQuery += ")"
        let rows = try await sql.raw(rowsQuery).all()
        // 预取涉及的配置
        var configCache: [Int: (storage: String, config: StorageConfig)] = [:]
        for row in rows {
            let path = (try? row.decode(column: "path", as: String.self)) ?? ""
            let configId = (try? row.decode(column: "configId", as: Int.self)) ?? 0
            if configCache[configId] == nil {
                if let cfgRow = try await sql.raw("SELECT storage, config FROM file_config WHERE id = \(bind: configId) LIMIT 1").first() {
                    let s = (try? cfgRow.decode(column: "storage", as: String.self)) ?? "local"
                    let c = FileService.decodeConfig(try? cfgRow.decode(column: "config", as: String.self))
                    configCache[configId] = (s, c)
                }
            }
            if let cfg = configCache[configId] {
                try? await StorageFactory.create(cfg.storage, cfg.config).delete(path)
            }
        }
        var del: SQLQueryString = "DELETE FROM file WHERE id IN ("
        del += SqlUtil.inList(ids)
        del += ")"
        _ = try await sql.raw(del).all()
    }

    // ========== 存储配置 ==========

    func configList(_ req: Request, _ dto: ReqInfraFileConfigList) async throws -> (rows: [InfraFileConfigVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let name = dto.name, !name.isEmpty { whereFrag += " AND name LIKE \(bind: "%\(name)%")" }
        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM file_config"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0
        var rowsQuery: SQLQueryString = SQLQueryString(stringLiteral: "SELECT \(FileService.configCols) FROM file_config")
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all()
        let vos = try rows.map { row -> InfraFileConfigVO in
            let config = FileService.decodeConfig(try? row.decode(column: "config", as: String.self))
            return InfraFileConfigVO(
                id: try row.decode(column: "id", as: Int.self),
                name: (try? row.decode(column: "name", as: String.self)) ?? "",
                storage: (try? row.decode(column: "storage", as: String.self)) ?? "local",
                config: FileService.maskConfig(config),
                master: (try? row.decode(column: "master", as: String.self)) ?? "0",
                createBy: (try? row.decode(column: "createBy", as: String.self)) ?? "",
                createTime: (try? row.decode(column: "createTime", as: Date?.self)) ?? nil,
                updateBy: (try? row.decode(column: "updateBy", as: String.self)) ?? "",
                updateTime: (try? row.decode(column: "updateTime", as: Date?.self)) ?? nil,
                remark: (try? row.decode(column: "remark", as: String.self)) ?? ""
            )
        }
        return (vos, total)
    }

    func addConfig(_ req: Request, _ dto: ReqInfraFileConfig) async throws {
        let master = dto.master ?? "0"
        if master == "1" && !FileService.supportedMasterStorages.contains(dto.storage) {
            throw apiError("当前不支持该存储类型作为主配置: \(dto.storage)")
        }
        let now = utcNowString()
        let configJson = FileService.encodeConfig(dto.config)
        let insert: SQLQueryString = """
            INSERT INTO file_config (name, storage, config, master, create_by, update_by, remark, create_time, update_time)
            VALUES (\(bind: dto.name), \(bind: dto.storage), \(bind: configJson), \(bind: master),
                    \(bind: ""), \(bind: ""), \(bind: ""), \(bind: now), \(bind: now))
            """
        _ = try await req.sql.raw(insert).all()
        clearCache()
    }

    func updateConfig(_ req: Request, _ dto: ReqInfraFileConfig) async throws {
        guard let id = dto.id else { throw apiError("参数错误") }
        let sql = req.sql
        guard let existRow = try await sql.raw("SELECT config FROM file_config WHERE id = \(bind: id) LIMIT 1").first() else {
            throw apiError("存储配置不存在")
        }
        let master = dto.master ?? "0"
        if master == "1" && !FileService.supportedMasterStorages.contains(dto.storage) {
            throw apiError("当前不支持该存储类型作为主配置: \(dto.storage)")
        }
        // 密钥子键留空/打码值则保持原值，避免把出参打码的 ****** 写回覆盖真实凭据
        let existing = FileService.decodeConfig(try? existRow.decode(column: "config", as: String.self))
        let merged = FileService.mergeConfigSecrets(dto.config, existing)
        let configJson = FileService.encodeConfig(merged)
        let now = utcNowString()
        let update: SQLQueryString = """
            UPDATE file_config SET name = \(bind: dto.name), storage = \(bind: dto.storage), config = \(bind: configJson),
                   master = \(bind: master), update_time = \(bind: now)
            WHERE id = \(bind: id)
            """
        _ = try await sql.raw(update).all()
        clearCache()
    }

    // 设为主配置：先把所有 master='1' 降级，再把目标升为主（两条独立 UPDATE，对齐 NestJS）
    func setMaster(_ req: Request, id: Int) async throws {
        let sql = req.sql
        guard let row = try await sql.raw("SELECT storage FROM file_config WHERE id = \(bind: id) LIMIT 1").first() else {
            throw apiError("存储配置不存在")
        }
        let storage = (try? row.decode(column: "storage", as: String.self)) ?? "local"
        if !FileService.supportedMasterStorages.contains(storage) {
            throw apiError("当前不支持该存储类型作为主配置: \(storage)")
        }
        let now = utcNowString()
        _ = try await sql.raw("UPDATE file_config SET master = \(bind: "0"), update_time = \(bind: now) WHERE master = \(bind: "1")").all()
        _ = try await sql.raw("UPDATE file_config SET master = \(bind: "1"), update_time = \(bind: now) WHERE id = \(bind: id)").all()
        clearCache()
    }

    func deleteConfig(_ req: Request, ids: [Int]) async throws {
        if ids.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM file_config WHERE id IN ("
        del += SqlUtil.inList(ids)
        del += ")"
        _ = try await req.sql.raw(del).all()
        clearCache()
    }

    // ===== 私有辅助 =====

    // 提取扩展名（含点），复刻 Node path.extname：取 basename 最后一个 '.' 起；无点或以点开头返回 ''
    static func extname(_ name: String) -> String {
        let base = (name as NSString).lastPathComponent
        guard let dot = base.lastIndex(of: "."), dot != base.startIndex else { return "" }
        return String(base[dot...])
    }

    // yyyy/MM/dd（UTC）
    private static func datePrefix() -> String {
        let fmt = DateFormatter()
        fmt.locale = Locale(identifier: "en_US_POSIX")
        fmt.dateFormat = "yyyy/MM/dd"
        fmt.timeZone = TimeZone(identifier: "UTC")!
        return fmt.string(from: Date())
    }

    static func decodeConfig(_ raw: String?) -> StorageConfig {
        guard let raw = raw, let data = raw.data(using: .utf8),
              let config = try? JSONDecoder().decode(StorageConfig.self, from: data) else {
            return StorageConfig()
        }
        return config
    }

    static func encodeConfig(_ config: StorageConfig) -> String {
        guard let data = try? JSONEncoder().encode(config), let json = String(data: data, encoding: .utf8) else { return "{}" }
        return json
    }

    // config 内密钥子键出参打码（accessKey/secretKey/password），endpoint/bucket/host 等仍可见
    static func maskConfig(_ config: StorageConfig) -> StorageConfig {
        var c = config
        if let v = c.accessKey, !v.isEmpty { c.accessKey = "******" }
        if let v = c.secretKey, !v.isEmpty { c.secretKey = "******" }
        if let v = c.password, !v.isEmpty { c.password = "******" }
        return c
    }

    // 更新时 config 内密钥子键若留空/打码值(纯 * 串)，保持原值不覆盖
    static func mergeConfigSecrets(_ incoming: StorageConfig, _ existing: StorageConfig) -> StorageConfig {
        var merged = incoming
        if isMaskedOrEmpty(merged.accessKey) { merged.accessKey = existing.accessKey }
        if isMaskedOrEmpty(merged.secretKey) { merged.secretKey = existing.secretKey }
        if isMaskedOrEmpty(merged.password) { merged.password = existing.password }
        return merged
    }

    private static func isMaskedOrEmpty(_ value: String?) -> Bool {
        guard let value = value, !value.isEmpty else { return true }
        return value.range(of: "^\\*+$", options: .regularExpression) != nil
    }
}
