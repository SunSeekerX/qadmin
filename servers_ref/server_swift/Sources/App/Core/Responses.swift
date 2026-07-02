import Vapor

// 响应信封 —— 对齐 NestJS AjaxResult + ReponseTransformInterceptor：
// 成功一律包成 { code:200, msg:"Ok", data: <返回值> }，业务字段全部进 data 顶层字段，禁平铺到 root。
// 失败 { code, msg, errCode? }（不带 data）由 EnvelopeErrorMiddleware 渲染。
// 各端点用专属 Encodable：外层 code/msg/data，业务字段收进对应 *Data payload。

// 登录响应 { code, msg, data:{ token } }
struct LoginResponse: Content {
    var code = 200
    var msg = "Ok"
    var data: LoginData
}

struct LoginData: Content {
    var token: String
}

// getInfo 响应 { code, msg, data:{ user, roles, permissions } }
struct GetInfoResponse: Content {
    var code = 200
    var msg = "Ok"
    var data: GetInfoData
}

struct GetInfoData: Content {
    var user: UserInfoVO
    var roles: [String]
    var permissions: [String]
}

// getInfo 里的 user 对象（前端用 user.userName / user.avatar）
struct UserInfoVO: Content {
    var userId: Int
    var userName: String
    var nickName: String
    var avatar: String
    var deptId: Int?
    var deptName: String
}

// getRouters 响应：前端 permission.js 读 res.data，故包到 { code, msg, data: [...] }
struct GetRoutersResponse: Content {
    var code = 200
    var msg = "Ok"
    var data: [RouterVO]
}

// 验证码响应 { code, msg, data:{ captchaEnabled, img, uuid } }
struct CaptchaResponse: Content {
    var code = 200
    var msg = "Ok"
    var data: CaptchaData
}

struct CaptchaData: Content {
    var captchaEnabled: Bool
    var img: String?
    var uuid: String?
}

// check-captcha-required 响应 { code, msg, data:{ captchaRequired } }
struct CaptchaRequiredResponse: Content {
    var code = 200
    var msg = "Ok"
    var data: CaptchaRequiredData
}

struct CaptchaRequiredData: Content {
    var captchaRequired: Bool
}

// 通用成功（logout 等无 payload）：NestJS 返回 undefined → data 不含，故仅 { code, msg }
struct OkResponse: Content {
    var code = 200
    var msg = "Ok"
}

// ========== RBAC 管理通用响应信封 ==========

// 列表响应 { code, msg, data:{ rows, total } }（对齐 PaginatedDto）
struct PageResponse<T: Content>: Content {
    var code = 200
    var msg = "Ok"
    var data: PageData<T>
    init(rows: [T], total: Int) { self.data = PageData(rows: rows, total: total) }
}

struct PageData<T: Content>: Content {
    var rows: [T]
    var total: Int
}

// 任意 data 响应 { code, msg, data: <T> }
struct DataResponse<T: Content>: Content {
    var code = 200
    var msg = "Ok"
    var data: T
    init(_ data: T) { self.data = data }
}

// data 可空响应（详情查不到时 data 省略）
struct OptionalDataResponse<T: Content>: Content {
    var code = 200
    var msg = "Ok"
    var data: T?
    init(_ data: T?) { self.data = data }
}

// 标量 data 响应（config 值字符串 / 租户编号 number|null），data 为标量直挂
struct ScalarStringResponse: Content {
    var code = 200
    var msg = "Ok"
    var data: String
    init(_ data: String) { self.data = data }
}

struct ScalarIntResponse: Content {
    var code = 200
    var msg = "Ok"
    var data: Int?
    init(_ data: Int?) { self.data = data }
}
