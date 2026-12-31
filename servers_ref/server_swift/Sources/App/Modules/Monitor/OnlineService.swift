import Foundation
import Redis
import Vapor

// 在线用户服务（对齐 NestJS mon_online.service.ts）。
// 读 qadmin:admin:online:{userId}:{sessionId} pattern（SCAN，禁 KEYS）→ AdminOnlineFields JSON，按 ip/name 过滤。
// 强退：单条删指定 session online key + 从单/多会话 token 撤销登录态。
enum OnlineService {
    // 在线用户列表（SCAN onlineAllPattern → 解码 JSON → 按 ipaddr/userName 过滤）
    static func list(_ redis: RedisClient, _ dto: ReqMonOnline) async throws -> [MonOnlineVO] {
        let ipaddr = dto.ipaddr ?? ""
        let userName = dto.userName ?? ""
        var result: [MonOnlineVO] = []
        var cursor = 0
        repeat {
            let (next, keys) = try await redis.scan(startingFrom: cursor, matching: RedisKeys.adminOnlineAllPattern, count: 100).get()
            cursor = next
            for key in keys {
                guard let raw = try await redis.get(RedisKey(key), as: String.self).get(),
                      let data = raw.data(using: .utf8),
                      // Redis 反序列化是系统边界：防损坏 JSON
                      let fields = try? JSONDecoder().decode(AdminOnlineFields.self, from: data),
                      let name = fields.userName, !name.isEmpty else { continue }
                let ip = fields.ipaddr ?? ""
                if !ipaddr.isEmpty && !ip.contains(ipaddr) { continue }
                if !userName.isEmpty && !name.contains(userName) { continue }
                // 在线记录和凭据的空闲有效期同步更新。
                // 负值两种：-1 无过期时间、-2 恰在 GET 与 TTL 之间过期；后者 GET 既已拿到值，按 0 表达"即将失效"
                let ttl = (try await redis.send(command: "TTL", with: [RESPValue(from: key)]).get()).int ?? -1
                let expireSec = ttl == -2 ? 0 : ttl
                result.append(MonOnlineVO(
                    tokenId: fields.tokenId ?? key,
                    userName: name,
                    browser: fields.browser ?? "",
                    deptName: fields.deptName ?? "",
                    ipaddr: ip,
                    loginTime: fields.loginTime ?? "",
                    os: fields.os ?? "",
                    expireSec: expireSec,
                    expireTime: expireSec >= 0 ? utcTime(offset: expireSec) : ""
                ))
            }
        } while cursor != 0
        return result
    }

    // 当前 UTC + expireSec 秒 → "yyyy-MM-dd'T'HH:mm:ss" 裸串（格式对齐同记录的 loginTime，前端按 UTC 解析后转业务时区）
    static func utcTime(offset: Int) -> String {
        let fmt = DateFormatter()
        fmt.locale = Locale(identifier: "en_US_POSIX")
        fmt.dateFormat = "yyyy-MM-dd'T'HH:mm:ss"
        fmt.timeZone = TimeZone(identifier: "UTC")!
        return fmt.string(from: Date().addingTimeInterval(TimeInterval(offset)))
    }

    // 单条强退：只踢指定 session，撤销对应登录态 token，再删该 online key（对齐 NestJS deletOnline）
    static func forceLogout(_ redis: RedisClient, tokenKey: String) async throws {
        if let userId = Int(tokenKey) {
            try await RedisService.clearSessions(redis, userId: userId)
            return
        }
        guard tokenKey.hasPrefix(RedisKeys.adminOnlinePrefix) else { return }
        let parts = tokenKey.dropFirst(RedisKeys.adminOnlinePrefix.count).split(separator: ":", maxSplits: 1)
        guard let first = parts.first, let userId = Int(first) else { return }
        let sid = parts.count == 2 ? String(parts[1]) : nil
        guard let raw = try await redis.get(RedisKey(tokenKey), as: String.self).get() else {
            if let sid { _ = try await redis.delete([RedisKey(RedisKeys.adminSessionToken(userId, sid))]).get() }
            return
        }
        let fields = try JSONDecoder().decode(AdminOnlineFields.self, from: Data(raw.utf8))
        if let token = fields.jwtToken, !token.isEmpty {
            try await RedisService.removeSession(redis, userId: userId, token: token, sessionId: sid)
        } else {
            _ = try await redis.delete([RedisKey(tokenKey)]).get()
        }
    }
}
