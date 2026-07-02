import Foundation
import Vapor

// 用户态本地上传（common/upload + 头像）。逐字对齐 NestJS shared/file_storage.saveLocalUpload + common/upload.controller。
// [人工决策-2026-06-27 00:28:14]（见 NestJS）：用户态上传不走 infra FileService（避免 System→Infra 循环依赖、无需进 file 管理表），
// 统一落盘到 uploadPath/<yyyy/MM/dd>/<uuid>.<ext>，返回 /upload 前缀的可访问路径（配合 configure.swift 静态托管）。
enum LocalUpload {
    static let maxFileSize = 20 * 1024 * 1024

    // 通用上传白名单：图片 + 常见文档；显式挡 .html/.svg/.js/可执行等（同源静态托管下可被利用做 XSS/钓鱼）。逐字对齐 NestJS uploadFileFilter
    static let allowedExts: Set<String> = [
        "jpg", "jpeg", "png", "gif", "webp", "bmp", "ico",
        "pdf", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "csv", "txt", "zip",
    ]

    // 扩展名白名单校验（含无扩展名拒绝），不通过抛错。对齐 NestJS makeExtFilter
    static func validate(originalName: String, size: Int) throws {
        if size > maxFileSize { throw apiError("上传文件超过大小限制(20MB)") }
        let ext = fileExt(originalName)
        if !allowedExts.contains(ext) {
            throw apiError("不支持的上传文件类型: \(ext.isEmpty ? "无扩展名" : "." + ext)")
        }
    }

    // 落盘到 uploadPath/<yyyy/MM/dd>/<uuid>.<ext>，返回 /upload/<yyyy/MM/dd>/<uuid>.<ext>
    // 优先用原文件名后缀；无后缀（如裁剪 Blob）按 mime 兜底，避免落盘无扩展名（nosniff 下浏览器无法渲染）
    static func save(content: [UInt8], originalName: String, mime: String) throws -> String {
        var ext = fileExt(originalName)
        if ext.isEmpty, let subtype = mime.split(separator: "/").last?.split(separator: "+").first {
            ext = String(subtype).lowercased()
        }
        let datePath = datePathUtc()
        let fileName = ext.isEmpty ? UUID().uuidString : "\(UUID().uuidString).\(ext)"
        let dir = (Env.shared.uploadPath as NSString).appendingPathComponent(datePath)
        try FileManager.default.createDirectory(atPath: dir, withIntermediateDirectories: true)
        let full = (dir as NSString).appendingPathComponent(fileName)
        try Data(content).write(to: URL(fileURLWithPath: full))
        return "/upload/\(datePath)/\(fileName)"
    }

    // 取小写扩展名（无点返回空串）
    private static func fileExt(_ name: String) -> String {
        guard let dot = name.lastIndex(of: ".") else { return "" }
        return String(name[name.index(after: dot)...]).lowercased()
    }

    // yyyy/MM/dd（按 UTC，进程 TZ 已强制 UTC）
    private static func datePathUtc() -> String {
        let fmt = DateFormatter()
        fmt.locale = Locale(identifier: "en_US_POSIX")
        fmt.dateFormat = "yyyy/MM/dd"
        fmt.timeZone = TimeZone(identifier: "UTC")!
        return fmt.string(from: Date())
    }
}
