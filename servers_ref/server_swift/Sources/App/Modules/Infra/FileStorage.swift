import Foundation

// 文件存储抽象（对齐 NestJS shared/file_storage.ts FileStorage）。
// local：本地磁盘（完整实现）。s3/ftp/sftp：Vapor 未引入对应 SDK，暂抛未实现（见 knownGap），
// 但 file_config 仍可管理这些配置，主配置走 local 即可正常上传下载。
protocol FileStorage {
    func upload(_ storagePath: String, _ content: [UInt8], _ mime: String) async throws -> String
    func delete(_ storagePath: String) async throws
    func getContent(_ storagePath: String) async throws -> [UInt8]
}

// 存储参数（对齐 NestJS StorageConfig；JSON 列解析而来）
struct StorageConfig: Codable {
    var basePath: String?
    var domain: String?
    var endpoint: String?
    var region: String?
    var bucket: String?
    var accessKey: String?
    var secretKey: String?
    var host: String?
    var port: Int?
    var username: String?
    var password: String?
}

// 本地磁盘存储
struct LocalStorage: FileStorage {
    let config: StorageConfig

    func upload(_ storagePath: String, _ content: [UInt8], _ mime: String) async throws -> String {
        let base = config.basePath ?? ""
        let full = (base as NSString).appendingPathComponent(storagePath)
        let dir = (full as NSString).deletingLastPathComponent
        try FileManager.default.createDirectory(atPath: dir, withIntermediateDirectories: true)
        try Data(content).write(to: URL(fileURLWithPath: full))
        let domain = (config.domain ?? "").replacingOccurrences(of: "/+$", with: "", options: .regularExpression)
        return "\(domain)/\(storagePath)".replacingOccurrences(of: "\\", with: "/")
    }

    func delete(_ storagePath: String) async throws {
        let full = ((config.basePath ?? "") as NSString).appendingPathComponent(storagePath)
        try? FileManager.default.removeItem(atPath: full)
    }

    func getContent(_ storagePath: String) async throws -> [UInt8] {
        let full = ((config.basePath ?? "") as NSString).appendingPathComponent(storagePath)
        return Array(try Data(contentsOf: URL(fileURLWithPath: full)))
    }
}

// s3/ftp/sftp 占位：Vapor 未引入对应 SDK（knownGap），用为非 local 主配置时上传/下载抛错
struct UnsupportedStorage: FileStorage {
    let kind: String
    func upload(_ storagePath: String, _ content: [UInt8], _ mime: String) async throws -> String {
        throw apiError("存储类型暂未实现: \(kind)（Swift 后端当前仅支持 local）")
    }
    func delete(_ storagePath: String) async throws {
        throw apiError("存储类型暂未实现: \(kind)（Swift 后端当前仅支持 local）")
    }
    func getContent(_ storagePath: String) async throws -> [UInt8] {
        throw apiError("存储类型暂未实现: \(kind)（Swift 后端当前仅支持 local）")
    }
}

// 按存储类型创建策略
enum StorageFactory {
    static func create(_ storage: String, _ config: StorageConfig) -> FileStorage {
        switch storage {
        case "local": return LocalStorage(config: config)
        default: return UnsupportedStorage(kind: storage)
        }
    }
}
