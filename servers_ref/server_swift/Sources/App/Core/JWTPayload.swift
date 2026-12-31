import JWT
import Vapor

// JWT payload —— 字段逐字对齐 NestJS login.interface.ts Payload + C# JwtService。
// HS256，secret = Env.jwtSecret（dev 默认 'qadmin-dev-shared-jwt-secret'，与 NestJS 一致才能互验）。
// claims: { userId, pv, sid, tenantId, exp, iat }。
struct QAdminJWTPayload: JWTPayload {
    var userId: Int
    var pv: Int
    var sid: String?
    var tenantId: Int
    var exp: ExpirationClaim
    var iat: Int?
    var sat: Int?
    var idle: Int?

    enum CodingKeys: String, CodingKey {
        case userId
        case pv
        case sid
        case tenantId
        case exp
        case iat
        case sat
        case idle
    }

    func verify(using signer: JWTSigner) throws {
        try exp.verifyNotExpired()
    }
}

// JWT 签发/校验封装。签名器统一用 HS256 + Env.jwtSecret。
struct JWTHelper {
    let signers: JWTSigners

    init() {
        let signers = JWTSigners()
        signers.use(.hs256(key: Env.shared.jwtSecret))
        self.signers = signers
    }

    // 签发 token：sid = uuid 去横线取前 12 位（对齐 NestJS issueToken）
    func sign(userId: Int, pv: Int, sid: String, tenantId: Int) throws -> String {
        let now = Int(Date().timeIntervalSince1970)
        let exp = Date(timeIntervalSince1970: TimeInterval(now + Env.shared.tokenPeriod))
        let payload = QAdminJWTPayload(
            userId: userId, pv: pv, sid: sid, tenantId: tenantId,
            exp: ExpirationClaim(value: exp), iat: now, sat: now, idle: Env.shared.adminSessionIdlePeriod
        )
        return try signers.sign(payload)
    }

    // 校验签名 + 过期。失败返回 nil（调用方按 SESSION_EXPIRED 处理）。
    func verify(_ token: String) -> QAdminJWTPayload? {
        try? signers.verify(token, as: QAdminJWTPayload.self)
    }
}

// 生成 sessionId：uuid 去横线取前 12 位（对齐 NestJS crypto.randomUUID().replace(/-/g,'').slice(0,12)）
func newSessionId() -> String {
    let raw = UUID().uuidString.replacingOccurrences(of: "-", with: "").lowercased()
    return String(raw.prefix(12))
}
