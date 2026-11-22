import Foundation
import Redis
import SQLKit
import Vapor

// 代理池管理服务 —— 行为对齐 NestJS proxy_pool.service.ts（管理后台 CRUD 子集）/ Go ProxyPoolService。
// 职责：biz_proxy / biz_proxy_group / biz_proxy_group_rel / biz_proxy_config CRUD + 传输层配置；
//       Redis 路由表契约维护（seed-if-absent configs/groups/members + INCR route:version + PUBLISH config-changed）。
// 写路径统一：MySQL → 同步 Redis configs/groups/members → INCR routeVersion → PUBLISH（其他后端转发实例据此重建 L1 路由表）。
// 注：转发热路径的 L1 路由表/运行态引擎在转发后端（NestJS/Go/Rust）承载，swift 管理后台不转发，故只维护 Redis 契约不持有内存路由表（见 knownGaps）。
//
// JSON 列（transport_config / config_json）：读出原始字符串解析为 AnyCodable 透传前端；写入序列化后存（对齐通用规则 JSON 列正确序列化）。
enum ProxyPoolService {
    // ========== 初始化数据 ==========

    // 页面初始化（代理 + 分组 + 关联 + 健康检查配置 + 全局传输配置）
    static func getInitData(_ sql: SQLDatabase) async throws -> AnyCodable {
        let proxies = try await findAllProxies(sql, order: "id DESC")
        let groups = try await findAllGroups(sql)
        let rels = try await sql.raw("SELECT proxy_id AS proxyId, group_id AS groupId FROM biz_proxy_group_rel WHERE 1=1\(ProxyTenant.and())").all(decoding: ProxyGroupRelRow.self)
        var proxyGroups: [String: [Int]] = [:]
        for rel in rels {
            proxyGroups[String(rel.proxyId), default: []].append(rel.groupId)
        }
        let healthCfg = try await getHealthCheckConfig(sql)
        let transportCfg = try await getTransportConfig(sql)
        return AnyCodable([
            "proxies": ["rows": proxies.map { proxyVOToDict($0) }, "total": proxies.count],
            "groups": ["rows": groups.map { groupVOToDict($0) }],
            "proxyGroups": proxyGroups,
            "healthCheckConfig": ["cronEnabled": healthCfg.cronEnabled],
            "transportConfig": transportCfg.value,
        ])
    }

    // ========== 代理 CRUD ==========

    static func findAll(_ sql: SQLDatabase, _ dto: ReqQueryProxy) async throws -> (rows: [ProxyVO], total: Int) {
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        whereFrag += ProxyTenant.and("biz_proxy")
        let fromFrag: SQLQueryString = " FROM biz_proxy"
        if let groupId = dto.groupId {
            whereFrag += " AND biz_proxy.id IN (SELECT proxy_id FROM biz_proxy_group_rel WHERE group_id = \(bind: groupId)\(ProxyTenant.and()))"
        }
        if let name = dto.name, !name.isEmpty { whereFrag += " AND biz_proxy.name LIKE \(bind: "%\(name)%")" }
        if let status = dto.status { whereFrag += " AND biz_proxy.status = \(bind: status)" }
        if let isHealthy = dto.isHealthy { whereFrag += " AND biz_proxy.is_healthy = \(bind: isHealthy)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt"
        countQuery += fromFrag
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = proxySelectCols
        rowsQuery += fromFrag
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY biz_proxy.id DESC"
        // 无分页参数则全量返回（对齐 NestJS findAll）
        if let pageNum = dto.pageNum, let pageSize = dto.pageSize, pageNum > 0, pageSize > 0 {
            rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(pageSize) OFFSET \((pageNum - 1) * pageSize)")
        }
        let rows = try await mapProxyRows(sql.raw(rowsQuery))
        return (rows, total)
    }

    static func findById(_ sql: SQLDatabase, id: Int) async throws -> ProxyVO? {
        var q: SQLQueryString = proxySelectCols
        q += " FROM biz_proxy WHERE id = \(bind: id)\(ProxyTenant.and()) LIMIT 1"
        guard let row = try await mapProxyRows(sql.raw(q)).first else { throw ProxyTenant.missing }
        return row
    }

    static func create(_ req: Request, _ dto: ReqCreateProxy, operatorName: String) async throws -> Int {
        let sql = req.sql
        let now = utcNowString()
        let tenantId = try ProxyTenant.requiredId()
        try await validateReferences(sql, backupProxyId: dto.backupProxyId, transport: dto.transportConfig)
        let tcJson = encodeTransportConfig(dto.transportConfig)
        let expiresAt = try normalizeExpiry(dto.expiresAt)
        let insert: SQLQueryString = """
            INSERT INTO biz_proxy (tenant_id, name, url, base_weight, tier, transport_config, expires_at, fallback_mode, backup_proxy_id, expiry_warn_days,
                                   create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: tenantId), \(bind: dto.name), \(bind: dto.url), \(bind: dto.baseWeight ?? 30), \(bind: dto.tier ?? 3), \(bind: tcJson),
                    \(bind: expiresAt), \(bind: dto.fallbackMode ?? "none"), \(bind: dto.backupProxyId), \(bind: dto.expiryWarnDays ?? 0),
                    \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: dto.remark ?? ""))
            """
        _ = try await sql.raw(insert).all()
        let id = try await lastInsertId(sql)
        try await syncConfigsToRedis(req)
        return id
    }

    // 批量创建（URL 校验 + 批量 INSERT，对齐 NestJS createMany）
    static func createMany(_ req: Request, items: [BatchCreateProxyItem], operatorName: String) async throws -> (created: Int, failed: Int, createdIds: [Int], errors: [[String: AnyCodable]]) {
        var errors: [[String: AnyCodable]] = []
        var valid: [BatchCreateProxyItem] = []
        for (i, item) in items.enumerated() {
            let url = item.url.trimmingCharacters(in: .whitespaces)
            if url.isEmpty {
                errors.append(["index": AnyCodable(i), "url": AnyCodable(item.url), "reason": AnyCodable("URL 为空")])
            } else if !ProxyPoolCore.isValidProxyUrl(url) {
                errors.append(["index": AnyCodable(i), "url": AnyCodable(url), "reason": AnyCodable("URL 格式错误，需要 protocol://host:port")])
            } else {
                valid.append(BatchCreateProxyItem(name: item.name, url: url))
            }
        }
        if valid.isEmpty { return (0, errors.count, [], errors) }

        let sql = req.sql
        let now = utcNowString()
        var createdIds: [Int] = []
        let tenantId = try ProxyTenant.requiredId()
        // 逐条 INSERT 取回各自 id（条数有限，管理后台低频，对齐 NestJS save(entities) 返回 id 列表）
        for item in valid {
            let insert: SQLQueryString = """
                INSERT INTO biz_proxy (tenant_id, name, url, create_by, update_by, create_time, update_time, remark)
                VALUES (\(bind: tenantId), \(bind: item.name), \(bind: item.url), \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: ""))
                """
            _ = try await sql.raw(insert).all()
            createdIds.append(try await lastInsertId(sql))
        }
        try await syncConfigsToRedis(req)
        return (valid.count, errors.count, createdIds, errors)
    }

    static func update(_ req: Request, id: Int, _ dto: ReqUpdateProxy, operatorName: String) async throws {
        let sql = req.sql
        _ = try await findById(sql, id: id)
        try await validateReferences(sql, backupProxyId: dto.backupProxyId, transport: dto.transportConfig)
        var update: SQLQueryString = "UPDATE biz_proxy SET update_by = \(bind: operatorName), update_time = \(bind: utcNowString())"
        if let name = dto.name { update += ", name = \(bind: name)" }
        if let url = dto.url { update += ", url = \(bind: url)" }
        if let status = dto.status { update += ", status = \(bind: status)" }
        if let baseWeight = dto.baseWeight { update += ", base_weight = \(bind: baseWeight)" }
        if let tier = dto.tier { update += ", tier = \(bind: tier)" }
        if dto.transportConfig != nil { update += ", transport_config = \(bind: encodeTransportConfig(dto.transportConfig))" }
        if let expiresAt = dto.expiresAt {
            let utc: String? = expiresAt.isEmpty ? nil : try normalizeExpiry(expiresAt)
            update += ", expires_at = \(bind: utc)"
        }
        if let fallbackMode = dto.fallbackMode { update += ", fallback_mode = \(bind: fallbackMode)" }
        if let backupProxyId = dto.backupProxyId { update += ", backup_proxy_id = \(bind: backupProxyId)" }
        if let expiryWarnDays = dto.expiryWarnDays { update += ", expiry_warn_days = \(bind: expiryWarnDays)" }
        update += " WHERE id = \(bind: id)\(ProxyTenant.and())"
        _ = try await sql.raw(update).all()
        try await syncConfigsToRedis(req)
    }

    static func delete(_ req: Request, id: Int) async throws {
        try await withGroupWriteLock(req) {
            let sql = req.sql
            _ = try await findById(sql, id: id)
            _ = try await sql.raw("DELETE FROM biz_proxy_group_rel WHERE proxy_id = \(bind: id)\(ProxyTenant.and())").all()
            _ = try await sql.raw("DELETE FROM biz_proxy WHERE id = \(bind: id)\(ProxyTenant.and())").all()
            _ = try await req.redis.hdel(String(id), from: RedisKey(ProxyPoolKeys.configs)).get()
            try await syncConfigsToRedis(req)
        }
    }

    static func deleteMany(_ req: Request, ids: [Int]) async throws {
        if ids.isEmpty { return }
        try await withGroupWriteLock(req) {
            let sql = req.sql
            try await requireProxyIds(sql, ids: ids)
            var delRel: SQLQueryString = "DELETE FROM biz_proxy_group_rel WHERE proxy_id IN ("
            delRel += SqlUtil.inList(ids); delRel += ")"
            delRel += ProxyTenant.and()
            _ = try await sql.raw(delRel).all()
            var del: SQLQueryString = "DELETE FROM biz_proxy WHERE id IN ("
            del += SqlUtil.inList(ids); del += ")"
            del += ProxyTenant.and()
            _ = try await sql.raw(del).all()
            for id in ids { _ = try await req.redis.hdel(String(id), from: RedisKey(ProxyPoolKeys.configs)).get() }
            try await syncConfigsToRedis(req)
        }
    }

    // ========== 分组管理 ==========

    static func findAllGroups(_ sql: SQLDatabase) async throws -> [ProxyGroupVO] {
        var q: SQLQueryString = groupSelectCols
        q += " FROM biz_proxy_group WHERE 1=1\(ProxyTenant.and()) ORDER BY sort ASC, id ASC"
        return try await mapGroupRows(sql.raw(q))
    }

    static func createGroup(_ req: Request, _ dto: ReqCreateProxyGroup, operatorName: String) async throws -> Int {
        let sql = req.sql
        let tenantId = try ProxyTenant.requiredId()
        try await validateReferences(sql, backupProxyId: nil, transport: dto.transportConfig)
        let now = utcNowString()
        let tcJson = encodeTransportConfig(dto.transportConfig)
        let insert: SQLQueryString = """
            INSERT INTO biz_proxy_group (tenant_id, name, description, status, sort, transport_config, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: tenantId), \(bind: dto.name), \(bind: dto.description), \(bind: dto.status ?? 1), \(bind: dto.sort ?? 0), \(bind: tcJson),
                    \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: ""))
            """
        _ = try await sql.raw(insert).all()
        let id = try await lastInsertId(sql)
        try await syncGroupsToRedis(req)
        return id
    }

    static func updateGroup(_ req: Request, id: Int, _ dto: ReqUpdateProxyGroup, operatorName: String) async throws {
        let sql = req.sql
        try await requireGroups(sql, ids: [id])
        try await validateReferences(sql, backupProxyId: nil, transport: dto.transportConfig)
        var update: SQLQueryString = "UPDATE biz_proxy_group SET update_by = \(bind: operatorName), update_time = \(bind: utcNowString())"
        if let name = dto.name { update += ", name = \(bind: name)" }
        if let description = dto.description { update += ", description = \(bind: description)" }
        if let status = dto.status { update += ", status = \(bind: status)" }
        if let sort = dto.sort { update += ", sort = \(bind: sort)" }
        if dto.transportConfig != nil { update += ", transport_config = \(bind: encodeTransportConfig(dto.transportConfig))" }
        update += " WHERE id = \(bind: id)\(ProxyTenant.and())"
        _ = try await sql.raw(update).all()
        try await syncGroupsToRedis(req)
    }

    static func deleteGroup(_ req: Request, id: Int) async throws {
        try await withGroupWriteLock(req) {
            let sql = req.sql
            try await requireGroups(sql, ids: [id])
            // 受影响代理（更新其 groupIds 后回写 configs）
            let affected = try await sql.raw("SELECT proxy_id AS proxyId FROM biz_proxy_group_rel WHERE group_id = \(bind: id)\(ProxyTenant.and())").all(decoding: ProxyIdRow.self)
            _ = try await sql.raw("DELETE FROM biz_proxy_group_rel WHERE group_id = \(bind: id)\(ProxyTenant.and())").all()
            _ = try await sql.raw("DELETE FROM biz_proxy_group WHERE id = \(bind: id)\(ProxyTenant.and())").all()
            _ = try await req.redis.hdel(String(id), from: RedisKey(ProxyPoolKeys.groups)).get()
            _ = try await req.redis.delete([RedisKey(ProxyPoolKeys.groupMembers(id))]).get()
            for row in affected { try await syncSingleProxyConfig(req, proxyId: row.proxyId) }
            try await syncGroupsToRedis(req)
        }
    }

    static func getProxyGroupIds(_ sql: SQLDatabase, proxyId: Int) async throws -> [Int] {
        _ = try await findById(sql, id: proxyId)
        return try await sql.raw("SELECT group_id AS groupId FROM biz_proxy_group_rel WHERE proxy_id = \(bind: proxyId)\(ProxyTenant.and())").all(decoding: GroupIdRow.self).map { $0.groupId }
    }

    static func getProxiesGroupIds(_ sql: SQLDatabase, proxyIds: [Int]) async throws -> [String: [Int]] {
        if proxyIds.isEmpty { return [:] }
        try await requireProxyIds(sql, ids: proxyIds)
        var q: SQLQueryString = "SELECT proxy_id AS proxyId, group_id AS groupId FROM biz_proxy_group_rel WHERE proxy_id IN ("
        q += SqlUtil.inList(proxyIds); q += ")"
        q += ProxyTenant.and()
        let rels = try await sql.raw(q).all(decoding: ProxyGroupRelRow.self)
        var result: [String: [Int]] = [:]
        for rel in rels { result[String(rel.proxyId), default: []].append(rel.groupId) }
        return result
    }

    static func setProxyGroups(_ req: Request, proxyId: Int, groupIds: [Int]) async throws {
        try await withGroupWriteLock(req) {
            let sql = req.sql
            // 锁内校验代理存在
            _ = try await findById(sql, id: proxyId)
            let oldIds = try await getProxyGroupIds(sql, proxyId: proxyId)
            let uniqueIds = Array(Set(groupIds))
            // 校验目标分组存在
            try await requireGroups(sql, ids: uniqueIds)
            // MySQL: delete + insert
            _ = try await sql.raw("DELETE FROM biz_proxy_group_rel WHERE proxy_id = \(bind: proxyId)\(ProxyTenant.and())").all()
            if !uniqueIds.isEmpty {
                let now = utcNowString()
                for gid in uniqueIds {
                    _ = try await sql.raw("INSERT INTO biz_proxy_group_rel (tenant_id, proxy_id, group_id, create_by, update_by, create_time, update_time, remark) VALUES (\(bind: try ProxyTenant.requiredId()), \(bind: proxyId), \(bind: gid), \(bind: ""), \(bind: ""), \(bind: now), \(bind: now), \(bind: ""))").all()
                }
            }
            // Redis: SREM/SADD 差量更新成员集合
            let removed = oldIds.filter { !uniqueIds.contains($0) }
            let added = uniqueIds.filter { !oldIds.contains($0) }
            for gid in removed { _ = try await req.redis.srem([String(proxyId)], from: RedisKey(ProxyPoolKeys.groupMembers(gid))).get() }
            for gid in added { _ = try await req.redis.sadd([String(proxyId)], to: RedisKey(ProxyPoolKeys.groupMembers(gid))).get() }
            try await syncSingleProxyConfig(req, proxyId: proxyId)
            try await publishConfigChanged(req)
        }
    }

    // ========== 传输层配置 / 健康检查配置（biz_proxy_config config_json） ==========

    static func getTransportConfig(_ sql: SQLDatabase) async throws -> AnyCodable {
        guard let raw = try await configJsonRaw(sql, key: "transport") else { return AnyCodable([String: Any]()) }
        return decodeJsonAny(raw) ?? AnyCodable([String: Any]())
    }

    static func updateTransportConfig(_ req: Request, partial: AnyCodable) async throws -> AnyCodable {
        let sql = req.sql
        try await validateReferences(sql, backupProxyId: nil, transport: partial)
        // partial merge（去 nil 字段）
        let current = (try await configJsonRaw(sql, key: "transport")).flatMap { jsonToDict($0) } ?? [:]
        var merged = current
        if case let dict as [String: Any] = partial.value {
            for (k, v) in dict where !(v is NSNull) { merged[k] = v }
        }
        let mergedJson = dictToJson(merged)
        try await upsertConfigJson(req, key: "transport", description: "传输层配置", json: mergedJson)
        try await publishConfigChanged(req)
        return decodeJsonAny(mergedJson) ?? AnyCodable([String: Any]())
    }

    static func getHealthCheckConfig(_ sql: SQLDatabase) async throws -> HealthCheckConfigValue {
        guard let raw = try await configJsonRaw(sql, key: "health_check"), let dict = jsonToDict(raw) else { return HealthCheckConfigValue(cronEnabled: true) }
        return HealthCheckConfigValue(cronEnabled: (dict["cronEnabled"] as? Bool) ?? true)
    }

    static func updateHealthCheckConfig(_ req: Request, cronEnabled: Bool?) async throws -> HealthCheckConfigValue {
        let sql = req.sql
        let current = try await getHealthCheckConfig(sql)
        let merged = cronEnabled ?? current.cronEnabled
        let json = dictToJson(["cronEnabled": merged])
        try await upsertConfigJson(req, key: "health_check", description: "健康检查配置", json: json)
        try await publishConfigChanged(req)
        return HealthCheckConfigValue(cronEnabled: merged)
    }

    // ========== Redis 路由表契约 ==========

    // 同步全部代理配置到 Redis configs Hash + group members + INCR routeVersion + PUBLISH
    static func syncConfigsToRedis(_ req: Request) async throws {
        let sql = req.sql
        let proxies = try await findAllProxies(sql, order: "id ASC")
        let rels = try await sql.raw("SELECT proxy_id AS proxyId, group_id AS groupId FROM biz_proxy_group_rel WHERE 1=1\(ProxyTenant.and())").all(decoding: ProxyGroupRelRow.self)
        var groupMap: [Int: [Int]] = [:]
        for rel in rels { groupMap[rel.proxyId, default: []].append(rel.groupId) }
        for p in proxies {
            let config = staticConfig(from: p, groupIds: groupMap[p.id] ?? [])
            let json = encodeStaticConfig(config)
            _ = try await req.redis.hset(String(p.id), to: json, in: RedisKey(ProxyPoolKeys.configs)).get()
        }
        try await publishConfigChanged(req)
    }

    private static func syncSingleProxyConfig(_ req: Request, proxyId: Int) async throws {
        let sql = req.sql
        guard let p = try await findById(sql, id: proxyId) else { return }
        let groupIds = try await getProxyGroupIds(sql, proxyId: proxyId)
        let config = staticConfig(from: p, groupIds: groupIds)
        _ = try await req.redis.hset(String(proxyId), to: encodeStaticConfig(config), in: RedisKey(ProxyPoolKeys.configs)).get()
    }

    private static func syncGroupsToRedis(_ req: Request) async throws {
        let sql = req.sql
        let groups = try await findAllGroups(sql)
        for g in groups {
            let cache = ProxyGroupCache(id: g.id, tenantId: g.tenantId, name: g.name, status: g.status, transportConfig: decodeTransportConfig(g.transportConfig))
            let json = (try? JSONEncoder().encode(cache)).flatMap { String(data: $0, encoding: .utf8) } ?? "{}"
            _ = try await req.redis.hset(String(g.id), to: json, in: RedisKey(ProxyPoolKeys.groups)).get()
        }
        try await publishConfigChanged(req)
    }

    // INCR routeVersion + PUBLISH config-changed（其他转发后端据此重建 L1 路由表）
    static func publishConfigChanged(_ req: Request) async throws {
        let version = try await req.redis.increment(RedisKey(ProxyPoolKeys.routeVersion)).get()
        _ = try await req.redis.send(command: "PUBLISH", with: [
            RESPValue(from: ProxyPoolKeys.configChangedChannel),
            RESPValue(from: String(version)),
        ]).get()
    }

    // 分组写锁（deleteGroup / setProxyGroups / delete 共享，消除跨资源并发竞态；compare-and-del 释放）
    private static func withGroupWriteLock(_ req: Request, _ fn: () async throws -> Void) async throws {
        let lockKey = ProxyLockKeys.groupWriteLock
        let token = UUID().uuidString
        let result = try await req.redis.set(RedisKey(lockKey), to: token, onCondition: .keyDoesNotExist, expiration: .milliseconds(ProxyLockTTL.groupWriteLockMs)).get()
        guard case .ok = result else { throw apiError("分组操作正在进行中，请稍后重试") }
        do {
            try await fn()
        } catch {
            _ = try? await req.redis.send(command: "EVAL", with: [RESPValue(from: ProxyLua.releaseLock), RESPValue(from: 1), RESPValue(from: lockKey), RESPValue(from: token)]).get()
            throw error
        }
        _ = try? await req.redis.send(command: "EVAL", with: [RESPValue(from: ProxyLua.releaseLock), RESPValue(from: 1), RESPValue(from: lockKey), RESPValue(from: token)]).get()
    }

    // ========== 内部：行映射 + JSON 列处理 ==========

    private static let proxySelectCols: SQLQueryString = """
        SELECT biz_proxy.id, biz_proxy.tenant_id AS tenantId, biz_proxy.name, biz_proxy.url, biz_proxy.status, biz_proxy.is_healthy AS isHealthy,
               biz_proxy.last_health_check AS lastHealthCheck, biz_proxy.health_check_failures AS healthCheckFailures,
               biz_proxy.total_requests AS totalRequests, biz_proxy.success_requests AS successRequests,
               biz_proxy.avg_latency_ms AS avgLatencyMs, biz_proxy.base_weight AS baseWeight, biz_proxy.tier,
               biz_proxy.soft_concurrency_limit AS softConcurrencyLimit, biz_proxy.hard_concurrency_limit AS hardConcurrencyLimit,
               biz_proxy.last_capacity_probe AS lastCapacityProbe, biz_proxy.transport_config AS transportConfig,
               biz_proxy.expires_at AS expiresAt, biz_proxy.fallback_mode AS fallbackMode, biz_proxy.backup_proxy_id AS backupProxyId,
               biz_proxy.expiry_warn_days AS expiryWarnDays, biz_proxy.create_by AS createBy, biz_proxy.create_time AS createTime,
               biz_proxy.update_by AS updateBy, biz_proxy.update_time AS updateTime, biz_proxy.remark
        """

    private static func findAllProxies(_ sql: SQLDatabase, order: String) async throws -> [ProxyVO] {
        var q: SQLQueryString = proxySelectCols
        q += " FROM biz_proxy WHERE 1=1\(ProxyTenant.and())"
        q += SQLQueryString(stringLiteral: " ORDER BY \(order)")
        return try await mapProxyRows(sql.raw(q))
    }

    // 手动映射（transport_config JSON 列 → AnyCodable）
    private static func mapProxyRows(_ builder: SQLRawBuilder) async throws -> [ProxyVO] {
        let rows = try await builder.all()
        return rows.map { row in
            ProxyVO(
                id: (try? row.decode(column: "id", as: Int.self)) ?? 0,
                tenantId: (try? row.decode(column: "tenantId", as: Int.self)) ?? 0,
                name: (try? row.decode(column: "name", as: String.self)) ?? "",
                url: (try? row.decode(column: "url", as: String.self)) ?? "",
                status: (try? row.decode(column: "status", as: Int.self)) ?? 1,
                isHealthy: (try? row.decode(column: "isHealthy", as: Int.self)) ?? 1,
                lastHealthCheck: (try? row.decode(column: "lastHealthCheck", as: Date?.self)) ?? nil,
                healthCheckFailures: (try? row.decode(column: "healthCheckFailures", as: Int.self)) ?? 0,
                totalRequests: (try? row.decode(column: "totalRequests", as: Int.self)) ?? 0,
                successRequests: (try? row.decode(column: "successRequests", as: Int.self)) ?? 0,
                avgLatencyMs: (try? row.decode(column: "avgLatencyMs", as: Int.self)) ?? 0,
                baseWeight: (try? row.decode(column: "baseWeight", as: Int.self)) ?? 30,
                tier: (try? row.decode(column: "tier", as: Int.self)) ?? 3,
                softConcurrencyLimit: (try? row.decode(column: "softConcurrencyLimit", as: Int.self)) ?? 0,
                hardConcurrencyLimit: (try? row.decode(column: "hardConcurrencyLimit", as: Int.self)) ?? 0,
                lastCapacityProbe: (try? row.decode(column: "lastCapacityProbe", as: Date?.self)) ?? nil,
                transportConfig: decodeJsonAny((try? row.decode(column: "transportConfig", as: String?.self)) ?? nil),
                expiresAt: (try? row.decode(column: "expiresAt", as: Date?.self)) ?? nil,
                fallbackMode: (try? row.decode(column: "fallbackMode", as: String.self)) ?? "none",
                backupProxyId: (try? row.decode(column: "backupProxyId", as: Int?.self)) ?? nil,
                expiryWarnDays: (try? row.decode(column: "expiryWarnDays", as: Int.self)) ?? 0,
                createBy: (try? row.decode(column: "createBy", as: String?.self)) ?? nil,
                createTime: (try? row.decode(column: "createTime", as: Date?.self)) ?? nil,
                updateBy: (try? row.decode(column: "updateBy", as: String?.self)) ?? nil,
                updateTime: (try? row.decode(column: "updateTime", as: Date?.self)) ?? nil,
                remark: (try? row.decode(column: "remark", as: String?.self)) ?? nil
            )
        }
    }

    private static let groupSelectCols: SQLQueryString = """
        SELECT id, tenant_id AS tenantId, name, description, status, sort, transport_config AS transportConfig,
               create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
        """

    private static func mapGroupRows(_ builder: SQLRawBuilder) async throws -> [ProxyGroupVO] {
        let rows = try await builder.all()
        return rows.map { row in
            ProxyGroupVO(
                id: (try? row.decode(column: "id", as: Int.self)) ?? 0,
                tenantId: (try? row.decode(column: "tenantId", as: Int.self)) ?? 0,
                name: (try? row.decode(column: "name", as: String.self)) ?? "",
                description: (try? row.decode(column: "description", as: String?.self)) ?? nil,
                status: (try? row.decode(column: "status", as: Int.self)) ?? 1,
                sort: (try? row.decode(column: "sort", as: Int.self)) ?? 0,
                transportConfig: decodeJsonAny((try? row.decode(column: "transportConfig", as: String?.self)) ?? nil),
                createBy: (try? row.decode(column: "createBy", as: String?.self)) ?? nil,
                createTime: (try? row.decode(column: "createTime", as: Date?.self)) ?? nil,
                updateBy: (try? row.decode(column: "updateBy", as: String?.self)) ?? nil,
                updateTime: (try? row.decode(column: "updateTime", as: Date?.self)) ?? nil,
                remark: (try? row.decode(column: "remark", as: String?.self)) ?? nil
            )
        }
    }

    // 实体 → 静态配置（写 Redis configs 用，逐字对齐 NestJS buildStaticConfig）
    static func staticConfig(from p: ProxyVO, groupIds: [Int]) -> ProxyStaticConfig {
        ProxyStaticConfig(
            id: p.id, tenantId: p.tenantId, name: p.name, url: p.url, status: p.status,
            isHealthy: p.isHealthy == 1,
            baseWeight: p.baseWeight, tier: p.tier, groupIds: groupIds,
            softConcurrencyLimit: p.softConcurrencyLimit, hardConcurrencyLimit: p.hardConcurrencyLimit,
            transportConfig: decodeTransportConfig(p.transportConfig),
            expiresAtMs: p.expiresAt.map { Int($0.timeIntervalSince1970 * 1000) },
            fallbackMode: p.fallbackMode,
            backupProxyId: p.backupProxyId,
            expiryWarnDays: p.expiryWarnDays
        )
    }

    private static func encodeStaticConfig(_ config: ProxyStaticConfig) -> String {
        guard let data = try? JSONEncoder().encode(config), let json = String(data: data, encoding: .utf8) else { return "{}" }
        return json
    }

    // ========== JSON 列工具 ==========

    // AnyCodable(前端传入) → 序列化字符串；全空/nil → nil（不存）
    private static func encodeTransportConfig(_ any: AnyCodable?) -> String? {
        guard let any, case let dict as [String: Any] = any.value else { return nil }
        let cleaned = dict.filter { !($0.value is NSNull) }
        if cleaned.isEmpty { return nil }
        return dictToJson(cleaned)
    }

    private static func decodeTransportConfig(_ any: AnyCodable?) -> TransportConfig? {
        guard let any, case let dict as [String: Any] = any.value, !dict.isEmpty else { return nil }
        guard let data = try? JSONSerialization.data(withJSONObject: dict),
              let tc = try? JSONDecoder().decode(TransportConfig.self, from: data) else { return nil }
        return tc
    }

    private static func decodeJsonAny(_ raw: String?) -> AnyCodable? {
        guard let raw, let data = raw.data(using: .utf8) else { return nil }
        return try? JSONDecoder().decode(AnyCodable.self, from: data)
    }

    private static func jsonToDict(_ raw: String) -> [String: Any]? {
        guard let data = raw.data(using: .utf8) else { return nil }
        return (try? JSONSerialization.jsonObject(with: data)) as? [String: Any]
    }

    private static func dictToJson(_ dict: [String: Any]) -> String {
        guard let data = try? JSONSerialization.data(withJSONObject: dict), let json = String(data: data, encoding: .utf8) else { return "{}" }
        return json
    }

    private static func configJsonRaw(_ sql: SQLDatabase, key: String) async throws -> String? {
        guard let row = try await sql.raw("SELECT config_json AS configJson FROM biz_proxy_config WHERE config_key = \(bind: key) AND tenant_id = \(bind: try ProxyTenant.requiredId()) LIMIT 1").first() else { return nil }
        return (try? row.decode(column: "configJson", as: String?.self)) ?? nil
    }

    private static func upsertConfigJson(_ req: Request, key: String, description: String, json: String) async throws {
        let sql = req.sql
        let now = utcNowString()
        let tenantId = try ProxyTenant.requiredId()
        let exists = try await sql.raw("SELECT id FROM biz_proxy_config WHERE config_key = \(bind: key) AND tenant_id = \(bind: tenantId) LIMIT 1").first()
        if exists != nil {
            _ = try await sql.raw("UPDATE biz_proxy_config SET config_json = \(bind: json), update_time = \(bind: now) WHERE config_key = \(bind: key) AND tenant_id = \(bind: tenantId)").all()
        } else {
            _ = try await sql.raw("INSERT INTO biz_proxy_config (tenant_id, config_key, config_value, description, config_json, create_by, update_by, create_time, update_time, remark) VALUES (\(bind: tenantId), \(bind: key), \(bind: ""), \(bind: description), \(bind: json), \(bind: ""), \(bind: ""), \(bind: now), \(bind: now), \(bind: ""))").all()
        }
    }

    static func requireProxyIds(_ sql: SQLDatabase, ids: [Int]) async throws {
        let uniqueIds = Set(ids)
        if uniqueIds.isEmpty { return }
        let rows = try await sql.raw("SELECT id FROM biz_proxy WHERE id IN (\(SqlUtil.inList(Array(uniqueIds))))\(ProxyTenant.and())").all()
        if rows.count != uniqueIds.count { throw ProxyTenant.missing }
    }

    private static func requireGroups(_ sql: SQLDatabase, ids: [Int]) async throws {
        let uniqueIds = Set(ids)
        if uniqueIds.isEmpty { return }
        let rows = try await sql.raw("SELECT id FROM biz_proxy_group WHERE id IN (\(SqlUtil.inList(Array(uniqueIds))))\(ProxyTenant.and())").all()
        if rows.count != uniqueIds.count { throw ProxyTenant.missing }
    }

    private static func validateReferences(_ sql: SQLDatabase, backupProxyId: Int?, transport: AnyCodable?) async throws {
        if let backupProxyId, backupProxyId > 0 { _ = try await findById(sql, id: backupProxyId) }
        if let values = transport?.value as? [String: Any], let id = values["tlsFingerprintProfileId"] as? Int, id > 0 {
            _ = try await TlsFingerprintService.findById(sql, id: id)
        }
    }

    // 业务时区时间字符串 → UTC "yyyy-MM-dd HH:mm:ss"（空串=nil，对齐 NestJS parseBizTime）
    private static func normalizeExpiry(_ raw: String?) throws -> String? {
        guard let raw, !raw.isEmpty else { return nil }
        return BizTime.beginToUtc(raw) ?? raw
    }

    // ProxyVO/GroupVO → init data 字典（AnyCodable 透传，含 transportConfig）
    private static func proxyVOToDict(_ p: ProxyVO) -> [String: Any] {
        let data = (try? JSONEncoder.iso.encode(p)).flatMap { try? JSONSerialization.jsonObject(with: $0) } as? [String: Any]
        return data ?? [:]
    }

    private static func groupVOToDict(_ g: ProxyGroupVO) -> [String: Any] {
        let data = (try? JSONEncoder.iso.encode(g)).flatMap { try? JSONSerialization.jsonObject(with: $0) } as? [String: Any]
        return data ?? [:]
    }
}

// 行映射辅助结构
struct ProxyGroupRelRow: Content { var proxyId: Int; var groupId: Int }
struct ProxyIdRow: Content { var proxyId: Int }
struct GroupIdRow: Content { var groupId: Int }

// ISO8601 编码器（Date → ISO 字符串，与全局 ContentConfiguration 一致）
extension JSONEncoder {
    static let iso: JSONEncoder = {
        let e = JSONEncoder()
        e.dateEncodingStrategy = .iso8601
        return e
    }()
}
