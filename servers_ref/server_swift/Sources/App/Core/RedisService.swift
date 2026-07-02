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

    // 写登录会话（单/多会话），对齐 issueToken
    static func writeSession(_ redis: RedisClient, userId: Int, token: String, allowMultiSession: Bool) async throws {
        let ttl = Env.shared.tokenPeriod
        if allowMultiSession || Env.shared.isDemoEnv {
            // 多会话：清旧单键，加入 Set
            _ = try await redis.delete([RedisKey(RedisKeys.adminOnline(userId)), RedisKey(RedisKeys.adminToken(userId))]).get()
            let tokensKey = RedisKey(RedisKeys.adminTokens(userId))
            _ = try await redis.sadd([token], to: tokensKey).get()
            _ = try await redis.expire(tokensKey, after: .seconds(Int64(ttl))).get()
        } else {
            // 单会话：清旧 online session，覆盖单 token
            try await clearOnlineSessions(redis, userId: userId)
            _ = try await redis.set(
                RedisKey(RedisKeys.adminToken(userId)), to: token,
                onCondition: .none, expiration: .seconds(ttl)
            ).get()
        }
    }

    // getInfo 权限缓存回填（对齐 login.service.getInfo 的 pipeline）
    static func cacheUserInfo(
        _ redis: RedisClient, userId: Int,
        userName: String, nickName: String, deptId: String, deptName: String,
        permissions: [String], roleKeys: [String], rolesJson: String
    ) async throws {
        let ttl = Env.shared.tokenPeriod
        let permsJson = (try? String(data: JSONEncoder().encode(permissions), encoding: .utf8)) ?? "[]"
        let roleKeysJson = (try? String(data: JSONEncoder().encode(roleKeys), encoding: .utf8)) ?? "[]"
        try await setEx(redis, RedisKeys.adminName(userId), userName, ttl)
        try await setEx(redis, RedisKeys.adminNickName(userId), nickName, ttl)
        try await setEx(redis, RedisKeys.adminDeptId(userId), deptId, ttl)
        try await setEx(redis, RedisKeys.adminDeptName(userId), deptName, ttl)
        try await setEx(redis, RedisKeys.adminPermissions(userId), permsJson, ttl)
        try await setEx(redis, RedisKeys.adminRoleKeys(userId), roleKeysJson, ttl)
        try await setEx(redis, RedisKeys.adminRoles(userId), rolesJson, ttl)
    }

    // JWT 校验：token 在场（单键== 或 Set 成员）
    static func tokenPresent(_ redis: RedisClient, userId: Int, token: String) async throws -> Bool {
        let single = try await redis.get(RedisKey(RedisKeys.adminToken(userId)), as: String.self).get()
        if single == token { return true }
        let isMember = try await redis.sismember(token, of: RedisKey(RedisKeys.adminTokens(userId))).get()
        return isMember
    }

    // 密码版本号（JWT 校验比对 pv）
    static func version(_ redis: RedisClient, userId: Int) async throws -> Int? {
        let v = try await redis.get(RedisKey(RedisKeys.adminVersion(userId)), as: String.self).get()
        return v.flatMap { Int($0) }
    }

    // 登出：从 Set 移除 token，未命中则比对单键删除；删本会话 online
    static func removeSession(_ redis: RedisClient, userId: Int, token: String, sessionId: String?) async throws {
        let removed = try await redis.srem([token], from: RedisKey(RedisKeys.adminTokens(userId))).get()
        if removed == 0 {
            let single = try await redis.get(RedisKey(RedisKeys.adminToken(userId)), as: String.self).get()
            if single == token { _ = try await redis.delete([RedisKey(RedisKeys.adminToken(userId))]).get() }
        }
        if let sessionId, !sessionId.isEmpty {
            _ = try await redis.delete([RedisKey(RedisKeys.adminOnlineSession(userId, sessionId))]).get()
        }
        _ = try await redis.delete([RedisKey(RedisKeys.adminOnline(userId))]).get()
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
        _ = try await redis.delete([
            RedisKey(RedisKeys.adminToken(userId)),
            RedisKey(RedisKeys.adminTokens(userId)),
            RedisKey(RedisKeys.adminPermissions(userId)),
            RedisKey(RedisKeys.adminRoleKeys(userId)),
            RedisKey(RedisKeys.adminRoles(userId)),
            RedisKey(RedisKeys.adminDeptId(userId)),
            RedisKey(RedisKeys.adminDeptName(userId)),
            RedisKey(RedisKeys.adminName(userId)),
            RedisKey(RedisKeys.adminNickName(userId)),
        ]).get()
        _ = try await redis.delete([RedisKey(RedisKeys.adminOnline(userId))]).get()
        // 版本号存在(用户在线)才自增：使所有旧 pv 的 token 在守卫处失效；离线用户无需处理
        let exists = try await redis.exists([RedisKey(RedisKeys.adminVersion(userId))]).get()
        if exists > 0 { _ = try await redis.increment(RedisKey(RedisKeys.adminVersion(userId))).get() }
    }

    // 批量失效（角色/菜单变更通常影响多个用户）
    static func clearUserSessionCacheBatch(_ redis: RedisClient, userIds: [Int]) async throws {
        for userId in userIds { try await clearUserSessionCache(redis, userId: userId) }
    }

    // ===== 私有辅助 =====

    private static func setEx(_ redis: RedisClient, _ key: String, _ value: String, _ ttl: Int) async throws {
        _ = try await redis.set(RedisKey(key), to: value, onCondition: .none, expiration: .seconds(ttl)).get()
    }

    // 清某用户 online session（KISS：删旧单键 + SCAN 删 session 粒度）
    // 注：骨架阶段单会话覆盖场景足够，SCAN 删除留待完整移植
    private static func clearOnlineSessions(_ redis: RedisClient, userId: Int) async throws {
        _ = try await redis.delete([RedisKey(RedisKeys.adminOnline(userId))]).get()
    }
}
