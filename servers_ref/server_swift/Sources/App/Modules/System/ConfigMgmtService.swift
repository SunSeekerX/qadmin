import Redis
import SQLKit
import Vapor

// 参数配置服务（CRUD + 缓存穿透回填 + 失效广播）。raw SQL，显式列别名。
// 逐字对齐 NestJS sys_config.service.ts：
//   - lazyFindByConfigKey：GET 命中返回；未命中查 DB 回填 SET（TTL configCache）
//   - 写操作后 del 缓存 key → broadcastConfigChange（INCR version + PUBLISH refresh <version>）
//   - refreshCache：SCAN match configPattern 批量 del（禁 KEYS）
// 参数配置全局共享，不隔离租户（对齐 NestJS：SysConfig 非 TenantBaseEntity）。
enum ConfigMgmtService {
    // ===== 列表 =====
    static func list(_ req: Request, _ dto: ReqSysConfigList) async throws -> (rows: [SysConfigVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let configName = dto.configName, !configName.isEmpty { whereFrag += " AND config_name LIKE \(bind: "%\(configName)%")" }
        if let configKey = dto.configKey, !configKey.isEmpty { whereFrag += " AND config_key LIKE \(bind: "%\(configKey)%")" }
        if let configType = dto.configType, !configType.isEmpty { whereFrag += " AND config_type = \(bind: configType)" }
        if let begin = dto.params?.beginTime, let utc = BizTime.beginToUtc(begin) { whereFrag += " AND create_time >= \(bind: utc)" }
        if let end = dto.params?.endTime, let utc = BizTime.endToUtc(end) { whereFrag += " AND create_time <= \(bind: utc)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_config"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT config_id AS configId, config_name AS configName, config_key AS configKey, config_value AS configValue,
                   config_type AS configType, create_by AS createBy, create_time AS createTime,
                   update_by AS updateBy, update_time AS updateTime, remark
            FROM sys_config
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY config_id ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: SysConfigVO.self)
        return (rows, total)
    }

    // ===== 详情 =====
    static func findById(_ req: Request, configId: Int) async throws -> SysConfigVO? {
        let query: SQLQueryString = """
            SELECT config_id AS configId, config_name AS configName, config_key AS configKey, config_value AS configValue,
                   config_type AS configType, create_by AS createBy, create_time AS createTime,
                   update_by AS updateBy, update_time AS updateTime, remark
            FROM sys_config WHERE config_id = \(bind: configId) LIMIT 1
            """
        return try await req.sql.raw(query).first(decoding: SysConfigVO.self)
    }

    // ===== 新增/编辑（键名排重 + 改键名时删旧缓存 + 失效广播） =====
    static func addOrUpdate(_ req: Request, _ dto: ReqAddSysConfig, operatorName: String) async throws {
        let sql = req.sql
        if try await existsConfigKey(sql, configKey: dto.configKey, excludeId: dto.configId) {
            throw apiError("参数键值已存在，请更换")
        }
        let now = utcNowString()
        if let configId = dto.configId {
            let existing = try await findById(req, configId: configId)
            var update: SQLQueryString = "UPDATE sys_config SET config_name = \(bind: dto.configName), config_key = \(bind: dto.configKey), config_value = \(bind: dto.configValue), config_type = \(bind: dto.configType ?? "N"), update_by = \(bind: operatorName), update_time = \(bind: now)"
            if let remark = dto.remark { update += ", remark = \(bind: remark)" }
            update += " WHERE config_id = \(bind: configId)"
            _ = try await sql.raw(update).all()
            // 改键名时旧缓存 key 失效
            if let existing, existing.configKey != dto.configKey {
                _ = try await req.application.redis.delete([RedisKey(RedisKeys.config(existing.configKey))]).get()
            }
        } else {
            let insert: SQLQueryString = """
                INSERT INTO sys_config (config_name, config_key, config_value, config_type, create_by, update_by, create_time, update_time, remark)
                VALUES (\(bind: dto.configName), \(bind: dto.configKey), \(bind: dto.configValue), \(bind: dto.configType ?? "N"),
                        \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: dto.remark ?? ""))
                """
            _ = try await sql.raw(insert).all()
        }
        _ = try await req.application.redis.delete([RedisKey(RedisKeys.config(dto.configKey))]).get()
        try await broadcastConfigChange(req.application.redis)
    }

    // ===== 删除（删缓存 + 失效广播） =====
    static func delete(_ req: Request, configIds: [Int]) async throws {
        if configIds.isEmpty { return }
        let sql = req.sql
        var selectQuery: SQLQueryString = "SELECT config_key AS configKey FROM sys_config WHERE config_id IN ("
        selectQuery += SqlUtil.inList(configIds)
        selectQuery += ")"
        let keys = try await sql.raw(selectQuery).all().compactMap { try? $0.decode(column: "configKey", as: String.self) }
        var del: SQLQueryString = "DELETE FROM sys_config WHERE config_id IN ("
        del += SqlUtil.inList(configIds)
        del += ")"
        _ = try await sql.raw(del).all()
        if !keys.isEmpty {
            _ = try await req.application.redis.delete(keys.map { RedisKey(RedisKeys.config($0)) }).get()
        }
        try await broadcastConfigChange(req.application.redis)
    }

    // ===== 通过 configKey 懒查询参数值，并缓存回填（对齐 lazyFindByConfigKey） =====
    static func lazyFindByConfigKey(_ req: Request, configKey: String) async throws -> String {
        let redis = req.application.redis
        if let cached = try await redis.get(RedisKey(RedisKeys.config(configKey)), as: String.self).get() {
            return cached
        }
        let query: SQLQueryString = "SELECT config_value AS configValue FROM sys_config WHERE config_key = \(bind: configKey) LIMIT 1"
        let value = (try await req.sql.raw(query).first()?.decode(column: "configValue", as: String.self)) ?? ""
        _ = try await redis.set(RedisKey(RedisKeys.config(configKey)), to: value, onCondition: .none, expiration: .seconds(RedisKeyTTL.configCache)).get()
        return value
    }

    // ===== 清除缓存（SCAN match configPattern 批量删，禁 KEYS） =====
    static func refreshCache(_ req: Request) async throws {
        try await ScanUtil.deleteByPattern(req.application.redis, match: RedisKeys.configPattern)
    }

    // ===== 私有辅助 =====

    private static func existsConfigKey(_ sql: SQLDatabase, configKey: String, excludeId: Int?) async throws -> Bool {
        var query: SQLQueryString = "SELECT config_id AS configId FROM sys_config WHERE config_key = \(bind: configKey)"
        if let excludeId { query += " AND config_id <> \(bind: excludeId)" }
        query += " LIMIT 1"
        return try await sql.raw(query).first() != nil
    }

    // 失效广播：INCR version → PUBLISH refresh <version>（跨后端契约）
    private static func broadcastConfigChange(_ redis: RedisClient) async throws {
        let version = try await redis.increment(RedisKey(RedisKeys.configVersion)).get()
        _ = try await redis.send(command: "PUBLISH", with: [
            RESPValue(from: RedisKeys.configRefreshChannel),
            RESPValue(from: String(version)),
        ]).get()
    }
}

// SCAN 删除工具（禁 KEYS，对齐 NestJS scanStream 批量 del）
enum ScanUtil {
    static func deleteByPattern(_ redis: RedisClient, match: String) async throws {
        var cursor = 0
        repeat {
            let (next, keys) = try await redis.scan(startingFrom: cursor, matching: match, count: 100).get()
            cursor = next
            if !keys.isEmpty {
                _ = try await redis.delete(keys.map { RedisKey($0) }).get()
            }
        } while cursor != 0
    }
}
