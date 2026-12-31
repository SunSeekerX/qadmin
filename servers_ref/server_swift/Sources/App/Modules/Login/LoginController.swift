import Vapor

// 登录垂直切片控制器。薄壳：只做参数解析 + 调用 service。
// 端点对齐 NestJS LoginController。
struct LoginController: RouteCollection {
    let jwt: JWTHelper

    func boot(routes: RoutesBuilder) throws {
        // 公开端点（无守卫）
        routes.get("captchaImage", use: captchaImage)
        routes.get("check-captcha-required", use: checkCaptchaRequired)
        routes.post("login", use: login)
        routes.post("logout", use: logout)

        // 受保护端点（JWT 守卫）
        let protected = routes.grouped(JWTGuard(jwt: jwt))
        protected.post("session", "heartbeat", use: sessionHeartbeat)
        protected.get("getInfo", use: getInfo)
        protected.get("getRouters", use: getRouters)
    }

    // 图片验证码：仅当该 IP 失败达阈值（>=3）才下发（对齐 NestJS createImageCaptcha）
    func captchaImage(_ req: Request) async throws -> CaptchaResponse {
        let ip = clientIp(req)
        let attempts = try await RedisService.loginAttempts(req.application.redis, ip: ip)
        if attempts < 3 {
            return CaptchaResponse(data: CaptchaData(captchaEnabled: false, img: nil, uuid: nil))
        }
        let (svg, uuid, answer) = CaptchaService.create()
        try await RedisService.setCaptcha(req.application.redis, uuid: uuid, answer: answer)
        return CaptchaResponse(data: CaptchaData(captchaEnabled: true, img: svg, uuid: uuid))
    }

    // 是否需要验证码（登录页据此决定是否显示）
    func checkCaptchaRequired(_ req: Request) async throws -> CaptchaRequiredResponse {
        let ip = clientIp(req)
        let attempts = try await RedisService.loginAttempts(req.application.redis, ip: ip)
        return CaptchaRequiredResponse(data: CaptchaRequiredData(captchaRequired: attempts >= 3))
    }

    // 账号密码登录 → { token }
    func login(_ req: Request) async throws -> LoginResponse {
        let body = try req.content.decode(ReqLogin.self)
        let service = LoginService(req: req, jwt: jwt)
        let token = try await service.login(body)
        return LoginResponse(data: LoginData(token: token))
    }

    func sessionHeartbeat(_ req: Request) async throws -> DataResponse<SessionTimes> {
        guard let times = try req.requireUser().sessionTimes else {
            throw bizError("SESSION_EXPIRED", lang: req.requestLang)
        }
        return DataResponse(times)
    }

    // 获取用户信息
    func getInfo(_ req: Request) async throws -> GetInfoResponse {
        let user = try req.requireUser()
        let service = LoginService(req: req, jwt: jwt)
        let info = try await service.getInfo(userId: user.userId)
        return GetInfoResponse(data: info)
    }

    // 获取菜单路由（前端读 res.data）
    func getRouters(_ req: Request) async throws -> GetRoutersResponse {
        let user = try req.requireUser()
        let service = LoginService(req: req, jwt: jwt)
        let routers = try await service.getRouters(userId: user.userId)
        return GetRoutersResponse(data: routers)
    }

    // 退出登录：从 Authorization 取 token 删 session
    func logout(_ req: Request) async throws -> OkResponse {
        if let auth = req.headers.first(name: "Authorization"), auth.hasPrefix("Bearer ") {
            let token = String(auth.dropFirst("Bearer ".count))
            let service = LoginService(req: req, jwt: jwt)
            try await service.logout(token: token)
        }
        return OkResponse()
    }
}
