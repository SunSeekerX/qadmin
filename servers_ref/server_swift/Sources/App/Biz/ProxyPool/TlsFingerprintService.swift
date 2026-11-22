import AsyncHTTPClient
import Foundation
import NIOCore
import NIOSSL
import Redis
import SQLKit
import Vapor

// TLS 指纹配置服务 —— CRUD biz_tls_fingerprint_profile，对齐 NestJS tls_fingerprint.service.ts CRUD 子集。
// JSON 列 alpn_protocols 序列化存。CRUD 后 INCR 版本号 + PUBLISH 变更广播（转发后端据此 reload）。
// testProfile：对目标做真实 TLS 握手并应用指纹（ciphers/min/max/ALPN 经 NIOSSL TLSConfiguration）。
// knownGap：toTlsConnectOptions（指纹应用到转发连接）热路径专用未移植；ecdhCurve/sigalgs NIOSSL 未公开列级配置、
//           协商后的 cipher/protocol NIOSSL 公开 API 不暴露 → 报告「握手成功 + 已应用配置」而非协商真值。
enum TlsFingerprintService {
    struct TlsProfileRow: Content {
        var id: Int; var name: String; var description: String?
        var ciphers: String?; var ecdhCurve: String?; var sigalgs: String?
        var alpnProtocols: String?; var minVersion: String?; var maxVersion: String?
        var isBuiltin: Int; var status: Int; var sort: Int
        var createTime: Date?; var updateTime: Date?
    }

    private static let cols: SQLQueryString = """
        SELECT id, name, description, ciphers, ecdh_curve AS ecdhCurve, sigalgs, alpn_protocols AS alpnProtocols,
               min_version AS minVersion, max_version AS maxVersion, is_builtin AS isBuiltin, status, sort,
               create_time AS createTime, update_time AS updateTime
        FROM biz_tls_fingerprint_profile
        """

    static func findAll(_ sql: SQLDatabase) async throws -> [TlsFingerprintProfileVO] {
        var q: SQLQueryString = cols
        q += " WHERE 1=1\(ProxyTenant.tlsReadAnd()) ORDER BY sort ASC, id ASC"
        return try await sql.raw(q).all(decoding: TlsProfileRow.self).map(toVO)
    }

    static func findById(_ sql: SQLDatabase, id: Int) async throws -> TlsFingerprintProfileVO? {
        var q: SQLQueryString = cols
        q += " WHERE id = \(bind: id)\(ProxyTenant.tlsReadAnd()) LIMIT 1"
        guard let row = try await sql.raw(q).first(decoding: TlsProfileRow.self) else { throw ProxyTenant.missing }
        return toVO(row)
    }

    static func create(_ req: Request, _ dto: ReqCreateTlsProfile) async throws -> Int {
        let sql = req.sql
        let now = utcNowString()
        let tenantId = try ProxyTenant.requiredId()
        let alpn = encodeStringArray(dto.alpnProtocols)
        let insert: SQLQueryString = """
            INSERT INTO biz_tls_fingerprint_profile (tenant_id, name, description, ciphers, ecdh_curve, sigalgs, alpn_protocols,
                   min_version, max_version, is_builtin, status, sort, create_time, update_time)
            VALUES (\(bind: tenantId), \(bind: dto.name), \(bind: dto.description), \(bind: dto.ciphers), \(bind: dto.ecdhCurve), \(bind: dto.sigalgs), \(bind: alpn),
                    \(bind: dto.minVersion), \(bind: dto.maxVersion), \(bind: 0), \(bind: 1), \(bind: 0), \(bind: now), \(bind: now))
            """
        _ = try await sql.raw(insert).all()
        let id = try await lastInsertId(sql)
        try await notifyChanged(req)
        return id
    }

    static func update(_ req: Request, id: Int, _ dto: ReqUpdateTlsProfile) async throws {
        let sql = req.sql
        try await requireOwned(sql, id: id)
        var update: SQLQueryString = "UPDATE biz_tls_fingerprint_profile SET update_time = \(bind: utcNowString())"
        if let name = dto.name { update += ", name = \(bind: name)" }
        if let description = dto.description { update += ", description = \(bind: description)" }
        if let ciphers = dto.ciphers { update += ", ciphers = \(bind: ciphers)" }
        if let ecdhCurve = dto.ecdhCurve { update += ", ecdh_curve = \(bind: ecdhCurve)" }
        if let sigalgs = dto.sigalgs { update += ", sigalgs = \(bind: sigalgs)" }
        if let alpn = dto.alpnProtocols { update += ", alpn_protocols = \(bind: encodeStringArray(alpn))" }
        if let minVersion = dto.minVersion { update += ", min_version = \(bind: minVersion)" }
        if let maxVersion = dto.maxVersion { update += ", max_version = \(bind: maxVersion)" }
        if let status = dto.status { update += ", status = \(bind: status)" }
        if let sort = dto.sort { update += ", sort = \(bind: sort)" }
        update += " WHERE id = \(bind: id)\(ProxyTenant.and())"
        _ = try await sql.raw(update).all()
        try await notifyChanged(req)
    }

    static func remove(_ req: Request, id: Int) async throws {
        let sql = req.sql
        try await requireOwned(sql, id: id)
        guard let profile = try await findById(sql, id: id) else { throw ProxyTenant.missing }
        if profile.isBuiltin == 1 { throw apiError("内置配置不可删除") }
        _ = try await sql.raw("DELETE FROM biz_tls_fingerprint_profile WHERE id = \(bind: id)\(ProxyTenant.and())").all()
        try await notifyChanged(req)
    }

    // ========== 测试 ==========

    // 对目标做真实 TLS 握手，应用指定 profile 的 TLS 配置（profileId 不传/0 → 默认 TLS；-1 → 随机启用 profile）。
    // 报告握手成功/失败 + 应用的 profile 名（NIOSSL 公开 API 不暴露协商后的 cipher/protocol，见类注释 knownGap）。
    static func testProfile(_ req: Request, host: String, port: Int, profileId: Int?) async throws -> AnyCodable {
        if host.isEmpty { throw apiError("目标主机不能为空") }
        let profile = try await resolveProfile(req.sql, profileId: profileId)
        var tls = TLSConfiguration.makeClientConfiguration()
        tls.certificateVerification = .none
        if let ciphers = profile?.ciphers, !ciphers.isEmpty { tls.cipherSuites = ciphers }
        tls.minimumTLSVersion = parseTlsVersion(profile?.minVersion) ?? .tlsv12
        if let maxV = parseTlsVersion(profile?.maxVersion) { tls.maximumTLSVersion = maxV }
        let alpn = decodeAlpn(profile?.alpnProtocols)
        if !alpn.isEmpty { tls.applicationProtocols = alpn }

        var config = HTTPClient.Configuration()
        config.tlsConfiguration = tls
        config.timeout = HTTPClient.Configuration.Timeout(connect: .seconds(10), read: .seconds(10))
        config.redirectConfiguration = .disallow
        let client = HTTPClient(eventLoopGroupProvider: .singleton, configuration: config)
        defer { try? client.syncShutdown() }

        let profileName = profile?.name ?? "默认 TLS"
        do {
            var httpReq = HTTPClientRequest(url: "https://\(host):\(port)/")
            httpReq.method = .HEAD
            let res = try await client.execute(httpReq, timeout: .seconds(10))
            _ = try? await res.body.collect(upTo: 1 << 20)
            return AnyCodable([
                "protocol": "ok", "cipher": "negotiated", "authorized": true,
                "appliedProfile": profileName,
                "note": "swift 后端经 NIOSSL 完成握手并已应用 ciphers/version/ALPN；协商后的具体 cipher/protocol NIOSSL 公开 API 未暴露",
            ])
        } catch {
            req.logger.report(error: error)
            return AnyCodable(["protocol": "error", "cipher": "error", "authorized": false, "error": String(describing: error), "appliedProfile": profileName])
        }
    }

    // profileId: nil/0 → 默认；-1 → 随机启用 profile；其它 → 指定 profile
    private static func resolveProfile(_ sql: SQLDatabase, profileId: Int?) async throws -> TlsProfileRow? {
        guard let pid = profileId, pid != 0 else { return nil }
        if pid == -1 {
            var q: SQLQueryString = cols
            q += " WHERE status = 1\(ProxyTenant.tlsReadAnd()) ORDER BY rand() LIMIT 1"
            return try await sql.raw(q).first(decoding: TlsProfileRow.self)
        }
        var q: SQLQueryString = cols
        q += " WHERE id = \(bind: pid)\(ProxyTenant.tlsReadAnd()) LIMIT 1"
        guard let row = try await sql.raw(q).first(decoding: TlsProfileRow.self) else { throw ProxyTenant.missing }
        return row
    }

    private static func requireOwned(_ sql: SQLDatabase, id: Int) async throws {
        guard try await sql.raw("SELECT id FROM biz_tls_fingerprint_profile WHERE id = \(bind: id)\(ProxyTenant.and())").first() != nil else {
            throw ProxyTenant.missing
        }
    }

    private static func parseTlsVersion(_ v: String?) -> TLSVersion? {
        switch v {
        case "TLSv1": return .tlsv1
        case "TLSv1.1": return .tlsv11
        case "TLSv1.2": return .tlsv12
        case "TLSv1.3": return .tlsv13
        default: return nil
        }
    }

    // alpn_protocols JSON 列（["h2","http/1.1"]）→ [String]
    private static func decodeAlpn(_ raw: String?) -> [String] {
        guard let raw, let data = raw.data(using: .utf8), let arr = try? JSONDecoder().decode([String].self, from: data) else { return [] }
        return arr
    }

    // INCR tls_fp version + PUBLISH 变更广播（对齐 NestJS notifyChanged / Go notifyTlsChanged）
    private static func notifyChanged(_ req: Request) async throws {
        let version = try await req.redis.increment(RedisKey(TlsFingerprintKeys.versionKey)).get()
        _ = try await req.redis.send(command: "PUBLISH", with: [RESPValue(from: TlsFingerprintKeys.changedChannel), RESPValue(from: String(version))]).get()
    }

    private static func toVO(_ r: TlsProfileRow) -> TlsFingerprintProfileVO {
        TlsFingerprintProfileVO(
            id: r.id, name: r.name, description: r.description, ciphers: r.ciphers, ecdhCurve: r.ecdhCurve, sigalgs: r.sigalgs,
            alpnProtocols: r.alpnProtocols.flatMap { raw in raw.data(using: .utf8).flatMap { try? JSONDecoder().decode(AnyCodable.self, from: $0) } },
            minVersion: r.minVersion, maxVersion: r.maxVersion, isBuiltin: r.isBuiltin, status: r.status, sort: r.sort,
            createTime: r.createTime, updateTime: r.updateTime
        )
    }

    private static func encodeStringArray(_ arr: [String]?) -> String? {
        guard let arr else { return nil }
        return (try? JSONEncoder().encode(arr)).flatMap { String(data: $0, encoding: .utf8) }
    }
}
