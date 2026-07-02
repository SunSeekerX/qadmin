import Vapor

// 登录请求 DTO（对齐 NestJS ReqLoginDto / C# ReqLogin）：uuid? / code? / username / password / tenantId?
struct ReqLogin: Content {
    var uuid: String?
    var code: String?
    var username: String
    var password: String
    var tenantId: Int?
}
