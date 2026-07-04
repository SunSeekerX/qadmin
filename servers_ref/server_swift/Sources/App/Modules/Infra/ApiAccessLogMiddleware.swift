import Foundation
import Vapor

// API 访问日志中间件：每请求异步记访问日志（+5xx 时错误日志）。
// 对齐 NestJS ApiAccessLogInterceptor + PHP AccessLogMiddleware：最外层包裹整条链，
// 正常返回从 envelope 读 code/msg，抛异常按 BizError 推导 status/code/msg 后原样重抛。
// 热路径：写入 fire-and-forget（Task 内吞错只打印），绝不阻塞/影响请求本身。
// API_ACCESS_LOG_ENABLE=false 关闭。挂在 EnvelopeErrorMiddleware 之后（见 configure.swift）。
struct ApiAccessLogMiddleware: AsyncMiddleware {
    func respond(to req: Request, chainingTo next: AsyncResponder) async throws -> Response {
        if !Env.shared.apiAccessLogEnable { return try await next.respond(to: req) }
        let start = Date()
        do {
            let response = try await next.respond(to: req)
            let ms = Int(Date().timeIntervalSince(start) * 1000)
            let (code, msg) = ApiAccessLogMiddleware.envelopeCodeMsg(response)
            record(req, durationMs: ms, status: Int(response.status.code), resultCode: code, resultMsg: msg, error: nil)
            return response
        } catch {
            let ms = Int(Date().timeIntervalSince(start) * 1000)
            let (status, code, msg) = ApiAccessLogMiddleware.errorResult(error)
            record(req, durationMs: ms, status: status, resultCode: code, resultMsg: msg, error: error)
            throw error
        }
    }

    // fire-and-forget 落库：捕获请求上下文后在分离 Task 写库；吞错只打印（对齐 NestJS .catch(console.error)）
    private func record(_ req: Request, durationMs: Int, status: Int, resultCode: Int, resultMsg: String, error: Error?) {
        let userId = req.authedUser?.userId ?? 0
        let method = req.method.rawValue
        let url = String((req.url.string).prefix(255))
        let ip = String(clientIp(req).prefix(50))
        let ua = String((req.headers.first(name: .userAgent) ?? "").prefix(512))
        let params = ApiAccessLogMiddleware.buildParams(req)
        let msg = String(resultMsg.prefix(512))
        let sql = req.sql
        let now = utcNowString()
        // 仅服务端异常（status>=500）写错误日志；业务 BizError(code 500/HTTP 200) 走访问日志即可
        let exceptionName = error.map { ApiAccessLogMiddleware.shortName($0) } ?? ""
        let exceptionMessage = error.map { String("\($0)".prefix(60000)) } ?? ""
        Task {
            do {
                try await ApiLogService.addAccessLog(sql, userId: userId, method: method, url: url, params: params,
                                                     ip: ip, ua: ua, status: status, resultCode: resultCode,
                                                     resultMsg: msg, duration: durationMs, now: now)
            } catch { Logger(label: "apiLog").error("写访问日志失败: \(error)") }
            if error != nil && status >= 500 {
                do {
                    try await ApiLogService.addErrorLog(sql, userId: userId, method: method, url: url, params: params,
                                                        ip: ip, ua: ua, exceptionName: exceptionName,
                                                        exceptionMessage: exceptionMessage, exceptionStackTrace: exceptionMessage, now: now)
                } catch { Logger(label: "apiLog").error("写错误日志失败: \(error)") }
            }
        }
    }

    // requestParams = JSON({ query, body })，脱敏后截断 60000（Vapor 难拿原始 body dict，取 query + body 字符串）
    private static func buildParams(_ req: Request) -> String {
        var payload: [String: Any] = [:]
        if let queryString = req.url.query, !queryString.isEmpty {
            payload["query"] = LogScrub.scrub(parseQuery(queryString))
        }
        if let bodyData = req.body.data, bodyData.readableBytes > 0,
           let raw = bodyData.getString(at: bodyData.readerIndex, length: bodyData.readableBytes),
           let obj = try? JSONSerialization.jsonObject(with: Data(raw.utf8)) {
            payload["body"] = LogScrub.scrub(obj)
        }
        guard let data = try? JSONSerialization.data(withJSONObject: payload), let json = String(data: data, encoding: .utf8) else { return "{}" }
        return String(json.prefix(60000))
    }

    private static func parseQuery(_ qs: String) -> [String: String] {
        var dict: [String: String] = [:]
        for pair in qs.split(separator: "&") {
            let kv = pair.split(separator: "=", maxSplits: 1)
            let key = kv.first.map(String.init)?.removingPercentEncoding ?? ""
            let value = kv.count > 1 ? (String(kv[1]).removingPercentEncoding ?? "") : ""
            if !key.isEmpty { dict[key] = value }
        }
        return dict
    }

    // 从异常推导 [httpStatus, envelopeCode, msg]，对齐 PHP errorResult / NestJS errorResult
    private static func errorResult(_ error: Error) -> (status: Int, code: Int, msg: String) {
        if let biz = error as? BizError {
            return (Int(biz.status.code), biz.code, biz.messageText)
        }
        if let abort = error as? AbortError {
            return (Int(abort.status.code), Int(abort.status.code), abort.reason)
        }
        return (500, 500, "\(error)")
    }

    // 从响应体读 envelope code/msg；非 JSON（如下载二进制）兜底 code=200 msg=Ok
    private static func envelopeCodeMsg(_ response: Response) -> (code: Int, msg: String) {
        guard let buffer = response.body.buffer,
              let raw = buffer.getString(at: buffer.readerIndex, length: buffer.readableBytes),
              let obj = try? JSONSerialization.jsonObject(with: Data(raw.utf8)) as? [String: Any] else {
            return (200, "Ok")
        }
        let code = (obj["code"] as? Int) ?? 200
        let msg = (obj["msg"] as? String) ?? "Ok"
        return (code, msg)
    }

    // 异常类型短名（对齐 NestJS err.name）
    private static func shortName(_ error: Error) -> String {
        error is BizError ? "BizError" : String(describing: type(of: error))
    }
}
