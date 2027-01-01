import Foundation
import Redis
import Vapor

// Redis 操作封装（RediStack）。所有 key 经 RedisKeys 注册表，禁硬编码字符串散落。
// 登录态读写逐字对齐 NestJS login.service.ts / sys_auth.service.ts。
enum RedisService {
    // 原子版本号初始化（首登）：等价 NestJS Lua —— SET NX 后 GET，首次=1，已存在读回不覆盖。
    static func initVersion(_ redis: RedisClient, userId: Int) async throws -> Int {
        let script = "redis.call('SET', KEYS[1], ARGV[1], 'NX'); return redis.call('GET', KEYS[1])"
        let result = try await redis.send(
            command: "EVAL",
            with: [
                RESPValue(from: script),
                RESPValue(from: 1),
                RESPValue(from: RedisKeys.adminVersion(userId)),
                RESPValue(from: 1),
            ]
        ).get()
        return result.string.flatMap { Int($0) } ?? 1
    }

    // 防重复提交（对齐 NestJS RepeatSubmitGuard）：SET NX EX 抢锁；抢到放行，已存在则比对 body 相同即拦截、不同放行。
    // 用 Lua 保证「SET NX 失败 → GET 比对」原子（避免并发读改写）。返回 true=放行，false=拦截。
    static func repeatSubmitAllow(_ redis: RedisClient, key: String, body: String, interval: Int) async throws -> Bool {
        let script = """
        if redis.call('SET', KEYS[1], ARGV[1], 'NX', 'EX', ARGV[2]) then return 1 end
        if redis.call('GET', KEYS[1]) == ARGV[1] then return 0 end
        return 1
        """
        let result = try await redis.send(
            command: "EVAL",
            with: [
                RESPValue(from: script),
                RESPValue(from: 1),
                RESPValue(from: key),
                RESPValue(from: body),
                RESPValue(from: interval),
            ]
        ).get()
        return (result.int ?? 1) == 1
    }

    // 登录失败计数（对齐 sys_auth.service checkCaptchaRequired：>=3 需验证码）
    static func loginAttempts(_ redis: RedisClient, ip: String) async throws -> Int {
        let key = RedisKey(RedisKeys.loginAttempts(ip))
        let v = try await redis.get(key, as: String.self).get()
        return v.flatMap { Int($0) } ?? 0
    }

    static func incrLoginAttempts(_ redis: RedisClient, ip: String) async throws {
        let key = RedisKey(RedisKeys.loginAttempts(ip))
        _ = try await redis.increment(key).get()
        _ = try await redis.expire(key, after: .seconds(Int64(RedisKeyTTL.loginAttempts))).get()
    }

    static func resetLoginAttempts(_ redis: RedisClient, ip: String) async throws {
        _ = try await redis.delete([RedisKey(RedisKeys.loginAttempts(ip))]).get()
    }

    // 验证码：存答案文本，EX 300
    static func setCaptcha(_ redis: RedisClient, uuid: String, answer: String) async throws {
        _ = try await redis.set(
            RedisKey(RedisKeys.captchaImg(uuid)), to: answer,
            onCondition: .none, expiration: .seconds(RedisKeyTTL.captcha)
        ).get()
    }

    // 校验验证码：空或大小写无关不匹配则 false（不删，可重试）；匹配才删
    static func verifyCaptcha(_ redis: RedisClient, uuid: String?, code: String?) async throws -> Bool {
        guard let uuid, !uuid.isEmpty, let code, !code.isEmpty else { return false }
        let key = RedisKey(RedisKeys.captchaImg(uuid))
        guard let stored = try await redis.get(key, as: String.self).get() else { return false }
        if stored.lowercased() != code.lowercased() { return false }
        _ = try await redis.delete([key]).get()
        return true
    }

    private static func sessionEval(_ redis: RedisClient, script: String, keys: [String], args: [String]) async throws -> RESPValue {
        var params = [RESPValue(from: script), RESPValue(from: keys.count)]
        params += (keys + args).map { RESPValue(from: $0) }
        return try await redis.send(command: "EVAL", with: params).get()
    }

    // 凭据和在线记录同一空闲截止时间，签发前确认密码版本未变。
    static func writeSession(
        _ redis: RedisClient, userId: Int, token: String, sid: String, pv: Int,
        online: String, allowMultiSession: Bool
    ) async throws -> Bool {
        let multi = allowMultiSession || Env.shared.isDemoEnv
        if !multi { try await clearSessions(redis, userId: userId) }
        let key = multi ? RedisKeys.adminSessionToken(userId, sid) : RedisKeys.adminToken(userId)
        let script = """
        if redis.call('GET', KEYS[3]) ~= ARGV[3] then return 0 end
        redis.call('SET', KEYS[1], ARGV[1], 'EX', ARGV[4])
        redis.call('SET', KEYS[2], ARGV[2], 'EX', ARGV[4])
        return 1
        """
        let result = try await sessionEval(redis, script: script,
            keys: [key, RedisKeys.adminOnlineSession(userId, sid), RedisKeys.adminVersion(userId)],
            args: [token, online, String(pv), String(Env.shared.adminSessionIdlePeriod)])
        return result.int == 1
    }

    // getInfo 权限缓存回填（对齐 login.service.getInfo 的 pipeline）
    static func cacheUserInfo(
        _ redis: RedisClient, userId: Int,
        userName: String, nickName: String, deptId: String, deptName: String,
        permissions: [String], roleKeys: [String], rolesJson: String
    ) async throws {
        let permsJson = String(decoding: try JSONEncoder().encode(permissions), as: UTF8.self)
        let roleKeysJson = String(decoding: try JSONEncoder().encode(roleKeys), as: UTF8.self)
        let script = """
        for i = 1, #KEYS do
          local ttl = math.max(redis.call('TTL', KEYS[i]), tonumber(ARGV[#KEYS + 1]))
          redis.call('SET', KEYS[i], ARGV[i], 'EX', ttl)
        end
        return 1
        """
        _ = try await sessionEval(redis, script: script, keys: RedisKeys.adminCacheKeys(userId),
            args: [userName, nickName, deptId, deptName, permsJson, roleKeysJson, rolesJson, String(Env.shared.adminSessionIdlePeriod)])
    }

    // 一次读取凭据、空闲剩余时长和密码版本。新会话不允许从旧 Set 放行。
    static func sessionCredential(
        _ redis: RedisClient, userId: Int, token: String, sid: String, sliding: Bool
    ) async throws -> (key: String, ttl: Int, version: Int?)? {
        let other = sliding ? RedisKeys.adminSessionToken(userId, sid) : RedisKeys.adminTokens(userId)
        let script = """
        local key = KEYS[1]
        if redis.call('GET', key) ~= ARGV[1] then
          key = KEYS[3]
          if ARGV[2] == '1' then
            if redis.call('GET', key) ~= ARGV[1] then return nil end
          elseif redis.call('SISMEMBER', key, ARGV[1]) == 0 then return nil end
        end
        return {key, redis.call('TTL', key), redis.call('GET', KEYS[2]) or ''}
        """
        let result = try await sessionEval(redis, script: script,
            keys: [RedisKeys.adminToken(userId), RedisKeys.adminVersion(userId), other],
            args: [token, sliding ? "1" : "0"])
        guard let fields = result.array, let key = fields[0].string, let ttl = fields[1].int, ttl != -2 else { return nil }
        return (key, ttl, fields[2].string.flatMap { Int($0) })
    }

    static func slideSession(
        _ redis: RedisClient, key: String, userId: Int, sid: String, token: String, pv: Int, target: Int
    ) async throws -> Int? {
        let script = """
        if redis.call('GET', KEYS[1]) ~= ARGV[1] or redis.call('GET', KEYS[2]) ~= ARGV[2] then return -2 end
        local ttl = redis.call('TTL', KEYS[1])
        local target = tonumber(ARGV[3])
        if ttl <= 0 or ttl >= target then return ttl end
        redis.call('EXPIRE', KEYS[1], target)
        redis.call('EXPIRE', KEYS[3], target)
        for i = 4, #KEYS do
          local current = redis.call('TTL', KEYS[i])
          if current >= 0 and current < target then redis.call('EXPIRE', KEYS[i], target) end
        end
        return target
        """
        let keys = [key, RedisKeys.adminVersion(userId), RedisKeys.adminOnlineSession(userId, sid)] + RedisKeys.adminCacheKeys(userId)
        let result = try await sessionEval(redis, script: script, keys: keys, args: [token, String(pv), String(target)])
        return result.int
    }

    // 旧凭据只可撤销自身，不能删除新登录的凭据和在线记录。
    static func removeSession(_ redis: RedisClient, userId: Int, token: String, sessionId: String?) async throws {
        let script = """
        local removed = redis.call('SREM', KEYS[1], ARGV[1])
        if redis.call('GET', KEYS[2]) == ARGV[1] then removed = redis.call('DEL', KEYS[2]) end
        if KEYS[4] and redis.call('GET', KEYS[4]) == ARGV[1] then removed = redis.call('DEL', KEYS[4]) end
        if removed > 0 then redis.call('DEL', KEYS[3]) end
        return removed
        """
        var keys = [RedisKeys.adminTokens(userId), RedisKeys.adminToken(userId)]
        if let sid = sessionId, !sid.isEmpty {
            keys += [RedisKeys.adminOnlineSession(userId, sid), RedisKeys.adminSessionToken(userId, sid)]
        } else {
            keys.append(RedisKeys.adminOnline(userId))
        }
        _ = try await sessionEval(redis, script: script, keys: keys, args: [token])
    }

    // ===== 权限守卫 / 数据权限 读缓存（对齐 NestJS guards.ts / interceptors.ts 读 admin:permissions/role_keys/roles/dept_id） =====

    // 权限串集合（qadmin:admin:permissions:{userId} JSON 数组）；缓存缺失返回 nil（会话过期判定）
    static func permissions(_ redis: RedisClient, userId: Int) async throws -> [String]? {
        try await decodeStringArray(redis, RedisKeys.adminPermissions(userId))
    }

    // 角色键集合（qadmin:admin:role_keys:{userId} JSON 数组）；缓存缺失返回 nil
    static func roleKeys(_ redis: RedisClient, userId: Int) async throws -> [String]? {
        try await decodeStringArray(redis, RedisKeys.adminRoleKeys(userId))
    }

    // 角色对象数组（qadmin:admin:roles:{userId} JSON，含 dataScope/roleKey/roleId），数据权限拼 WHERE 用；缺失返回 nil
    static func roles(_ redis: RedisClient, userId: Int) async throws -> [SysRoleRow]? {
        guard let raw = try await redis.get(RedisKey(RedisKeys.adminRoles(userId)), as: String.self).get(),
              let data = raw.data(using: .utf8) else { return nil }
        return try? JSONDecoder().decode([SysRoleRow].self, from: data)
    }

    // 用户部门号缓存（qadmin:admin:dept_id:{userId}，字符串）；缺失返回 nil
    static func deptId(_ redis: RedisClient, userId: Int) async throws -> String? {
        try await redis.get(RedisKey(RedisKeys.adminDeptId(userId)), as: String.self).get()
    }

    // 操作人用户名缓存（qadmin:admin:name:{userId}）；写审计/更新人列用，缺失返回空串
    static func adminName(_ redis: RedisClient, userId: Int) async throws -> String {
        (try await redis.get(RedisKey(RedisKeys.adminName(userId)), as: String.self).get()) ?? ""
    }

    private static func decodeStringArray(_ redis: RedisClient, _ key: String) async throws -> [String]? {
        guard let raw = try await redis.get(RedisKey(key), as: String.self).get(),
              let data = raw.data(using: .utf8) else { return nil }
        return try? JSONDecoder().decode([String].self, from: data)
    }

    // ===== 会话失效（角色/菜单/数据权限/用户角色变更后强制相关用户重登，对齐 sys_redis_keys.clearUserSessionCache） =====

    // 失效某用户全部登录态缓存(token/权限/角色/资料/在线态)并自增版本号，使存量 JWT 在守卫处失效
    static func clearUserSessionCache(_ redis: RedisClient, userId: Int) async throws {
        // 版本号存在(用户在线)才自增：使所有旧 pv 的 token 在守卫处失效；离线用户无需处理
        let exists = try await redis.exists([RedisKey(RedisKeys.adminVersion(userId))]).get()
        if exists > 0 { _ = try await redis.increment(RedisKey(RedisKeys.adminVersion(userId))).get() }
        try await clearSessions(redis, userId: userId)
        _ = try await redis.delete(RedisKeys.adminCacheKeys(userId).map { RedisKey($0) }).get()
    }

    // 批量失效（角色/菜单变更通常影响多个用户）
    static func clearUserSessionCacheBatch(_ redis: RedisClient, userIds: [Int]) async throws {
        for userId in userIds { try await clearUserSessionCache(redis, userId: userId) }
    }

    static func clearSessions(_ redis: RedisClient, userId: Int) async throws {
        let keys = [RedisKeys.adminToken(userId), RedisKeys.adminTokens(userId), RedisKeys.adminOnline(userId)]
        _ = try await redis.delete(keys.map { RedisKey($0) }).get()
        for pattern in [RedisKeys.adminSessionToken(userId, "*"), RedisKeys.adminOnlinePattern(userId)] {
            var cursor = 0
            repeat {
                let (next, batch) = try await redis.scan(startingFrom: cursor, matching: pattern, count: 200).get()
                cursor = next
                if !batch.isEmpty { _ = try await redis.delete(batch.map { RedisKey($0) }).get() }
            } while cursor != 0
        }
    }

    // cron tracker 锁（qadmin:lock:cron:tracker:{name}，跨后端契约；TTL 2min，同一分钟窗口触发故恰好执行一次）
    static func runCronLocked(_ app: Application, name: String, _ fn: () async throws -> Void) async {
        let key = "qadmin:lock:cron:tracker:\(name)"
        do {
            let token = UUID().uuidString
            let result = try await app.redis.set(RedisKey(key), to: token, onCondition: .keyDoesNotExist, expiration: .milliseconds(120_000)).get()
            guard case .ok = result else { return }
            try await fn()
        } catch {
            app.logger.report(error: error)
        }
    }
}
