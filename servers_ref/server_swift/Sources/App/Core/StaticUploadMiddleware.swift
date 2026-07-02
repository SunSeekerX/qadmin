import Foundation
import Vapor

// /upload 前缀静态托管用户态上传文件（对齐 NestJS main.ts useStaticAssets(uploadPath,{prefix:'/upload'})）。
// 安全头：nosniff 防 MIME 嗅探；CSP sandbox 使 HTML/SVG 被沙箱化（脚本不执行）中和同源 XSS，图片经 <img> 引用不受影响。
// 在路由前拦截 GET/HEAD /upload/*，命中则直接读盘返回，否则交下一层。路径穿越（..）一律拒绝。
struct StaticUploadMiddleware: AsyncMiddleware {
    func respond(to req: Request, chainingTo next: AsyncResponder) async throws -> Response {
        guard req.method == .GET || req.method == .HEAD,
              req.url.path.hasPrefix("/upload/") else {
            return try await next.respond(to: req)
        }
        let relative = String(req.url.path.dropFirst("/upload/".count)).removingPercentEncoding ?? ""
        // 路径穿越防护：拒绝 .. 与绝对路径
        if relative.isEmpty || relative.contains("..") || relative.hasPrefix("/") {
            return Response(status: .forbidden)
        }
        let full = (Env.shared.uploadPath as NSString).appendingPathComponent(relative)
        var isDir: ObjCBool = false
        guard FileManager.default.fileExists(atPath: full, isDirectory: &isDir), !isDir.boolValue else {
            return Response(status: .notFound)
        }
        let res = req.fileio.streamFile(at: full)
        res.headers.replaceOrAdd(name: "X-Content-Type-Options", value: "nosniff")
        res.headers.replaceOrAdd(name: "Content-Security-Policy", value: "sandbox; default-src 'none'; img-src 'self'")
        return res
    }
}
