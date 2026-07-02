import Vapor

// 统一异常 → 信封 { code, msg, errCode? }。对齐 NestJS AllExceptionsFilter / C# GlobalExceptionFilter。
// BizError 按其 status 走（401/500→HTTP 200，403/400→HTTP=code）；其它异常→HTTP 500 code 500。
struct EnvelopeErrorMiddleware: AsyncMiddleware {
    func respond(to req: Request, chainingTo next: AsyncResponder) async throws -> Response {
        do {
            return try await next.respond(to: req)
        } catch let biz as BizError {
            // 空 bizCode（apiError 校验异常）不输出 errCode，对齐 NestJS ApiException 无 bizCode 时省略
            let errCode = biz.bizCode.isEmpty ? nil : biz.bizCode
            return try render(code: biz.code, msg: biz.messageText, errCode: errCode, http: biz.status)
        } catch let abort as AbortError {
            // Vapor 内建 abort（如路由 404）：code = HTTP 状态
            let code = Int(abort.status.code)
            return try render(code: code, msg: abort.reason, errCode: nil, http: abort.status)
        } catch {
            req.logger.report(error: error)
            let msg = Env.shared.isDev ? "\(error)" : "服务器内部错误"
            return try render(code: 500, msg: msg, errCode: nil, http: .ok)
        }
    }

    private func render(code: Int, msg: String, errCode: String?, http: HTTPResponseStatus) throws -> Response {
        struct ErrBody: Content {
            let code: Int
            let msg: String
            let errCode: String?
        }
        let res = Response(status: http)
        try res.content.encode(ErrBody(code: code, msg: msg, errCode: errCode), as: .json)
        res.headers.replaceOrAdd(name: .contentType, value: "application/json; charset=utf-8")
        return res
    }
}
