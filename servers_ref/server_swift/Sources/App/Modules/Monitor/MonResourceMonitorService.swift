import Foundation
import Redis
import SQLKit
import Vapor

// 资源趋势监控服务（对齐 NestJS mon_resource_monitor.service.ts）。
// 表大小快照（sys_table_size_snapshot，6h cron）+ Redis 内存采样（qadmin:sys:mem_snapshot list，1h cron，最多 168 条）。
// cron 由 ResourceCronLifecycle 后台 Task 驱动，分钟桶抢锁跨后端恰好执行一次。
enum MonResourceMonitorService {
    // ========== 表大小采集（6h cron）==========

    static func collectTableSizes(_ app: Application) async throws {
        let sql = app.sql
        let rows = try await rowsAsAny(sql.raw("SHOW TABLE STATUS"))
        let now = utcNowString()
        var inserted = 0
        for row in rows {
            guard let dict = row.value as? [String: Any] else { continue }
            let name = (dict["Name"] as? String) ?? ""
            if name.isEmpty { continue }
            let tableRows = anyToInt(dict["Rows"])
            let dataMb = (anyToDouble(dict["Data_length"]) / 1024 / 1024 * 100).rounded() / 100
            let indexMb = (anyToDouble(dict["Index_length"]) / 1024 / 1024 * 100).rounded() / 100
            _ = try await sql.raw("INSERT INTO sys_table_size_snapshot (snapshot_at, table_name, table_rows, data_size_mb, index_size_mb) VALUES (\(bind: now), \(bind: name), \(bind: tableRows), \(bind: dataMb), \(bind: indexMb))").all()
            inserted += 1
        }
        // 清理 30 天前快照
        let cutoff = utcStringDaysAgo(30)
        _ = try await sql.raw("DELETE FROM sys_table_size_snapshot WHERE snapshot_at < \(bind: cutoff)").all()
        app.logger.debug("[resource] 采集 \(inserted) 张表大小")
    }

    // 最新快照（取最大 snapshot_at 的全部行，按 data_size_mb 降序）
    static func getLatestTableSizes(_ sql: SQLDatabase) async throws -> [TableSizeRow] {
        guard let maxAt = try await sql.raw("SELECT MAX(snapshot_at) AS m FROM sys_table_size_snapshot").first()?.decode(column: "m", as: Date?.self) ?? nil else {
            return []
        }
        return try await sql.raw("SELECT id, snapshot_at AS snapshotAt, table_name AS tableName, table_rows AS tableRows, data_size_mb AS dataSizeMb, index_size_mb AS indexSizeMb FROM sys_table_size_snapshot WHERE snapshot_at = \(bind: maxAt) ORDER BY data_size_mb DESC").all(decoding: TableSizeRow.self)
    }

    // 指定表趋势
    static func getTableSizeTrend(_ sql: SQLDatabase, tableName: String, days: Int) async throws -> [TableSizeRow] {
        let cutoff = utcStringDaysAgo(days)
        return try await sql.raw("SELECT id, snapshot_at AS snapshotAt, table_name AS tableName, table_rows AS tableRows, data_size_mb AS dataSizeMb, index_size_mb AS indexSizeMb FROM sys_table_size_snapshot WHERE table_name = \(bind: tableName) AND snapshot_at > \(bind: cutoff) ORDER BY snapshot_at ASC").all(decoding: TableSizeRow.self)
    }

    // ========== Redis 内存采集（1h cron）==========

    static func collectRedisMemory(_ app: Application) async throws {
        let redis = app.redis
        let info = try await RedisInfoUtil.info(redis, section: "memory")
        let dbsize = try await RedisInfoUtil.dbsize(redis)
        let usedMemory = Int(info["used_memory"] ?? "0") ?? 0
        let usedMemoryHuman = info["used_memory_human"] ?? "0B"

        // SCAN 采样 + MEMORY USAGE
        let sampleSize = 2000
        let topN = 50
        var keySizes: [(key: String, bytes: Int, type: String, ttl: Int)] = []
        var cursor = 0
        var scanned = 0
        repeat {
            let (next, keys) = try await redis.scan(startingFrom: cursor, count: 200).get()
            cursor = next
            if keys.isEmpty { continue }
            let batch = Array(keys.prefix(min(keys.count, sampleSize - scanned)))
            for key in batch {
                let bytes = (try? await redis.send(command: "MEMORY", with: [RESPValue(from: "USAGE"), RESPValue(from: key)]).get().int) ?? 0
                let type = (try? await redis.send(command: "TYPE", with: [RESPValue(from: key)]).get().string) ?? "unknown"
                let ttl = (try? await redis.send(command: "TTL", with: [RESPValue(from: key)]).get().int) ?? -1
                keySizes.append((key, bytes ?? 0, type ?? "unknown", ttl ?? -1))
            }
            scanned += batch.count
        } while cursor != 0 && scanned < sampleSize

        keySizes.sort { $0.bytes > $1.bytes }
        let topKeys = keySizes.prefix(topN).map { ["key": $0.key, "bytes": $0.bytes, "type": $0.type, "ttl": $0.ttl] as [String: Any] }

        // 按前缀聚合（取前两段）
        var prefixMap: [String: (count: Int, totalBytes: Int)] = [:]
        for k in keySizes {
            let parts = k.key.split(separator: ":")
            let prefix = parts.count >= 2 ? parts.prefix(2).joined(separator: ":") : (parts.first.map(String.init) ?? k.key)
            let entry = prefixMap[prefix] ?? (0, 0)
            prefixMap[prefix] = (entry.count + 1, entry.totalBytes + k.bytes)
        }
        let prefixStats = prefixMap.map { ["prefix": $0.key, "count": $0.value.count, "totalBytes": $0.value.totalBytes] as [String: Any] }
            .sorted { ($0["totalBytes"] as! Int) > ($1["totalBytes"] as! Int) }
            .prefix(30)

        let snapshot: [String: Any] = [
            "snapshotAt": ISO8601DateFormatter().string(from: Date()),
            "totalKeys": dbsize,
            "usedMemory": usedMemory,
            "usedMemoryHuman": usedMemoryHuman,
            "sampledKeys": scanned,
            "topKeys": topKeys,
            "prefixStats": Array(prefixStats),
        ]
        let payload = (try? JSONSerialization.data(withJSONObject: snapshot)).flatMap { String(data: $0, encoding: .utf8) } ?? "{}"
        _ = try await redis.send(command: "LPUSH", with: [RESPValue(from: RedisKeys.redisMemSnapshot), RESPValue(from: payload)]).get()
        _ = try await redis.send(command: "LTRIM", with: [RESPValue(from: RedisKeys.redisMemSnapshot), RESPValue(from: 0), RESPValue(from: SysRedisKeyLimits.memSnapshotMax - 1)]).get()
        app.logger.debug("[resource] Redis 采样 \(scanned) key")
    }

    // 最新 Redis 内存快照（含 topKeys 详情）
    static func getLatestRedisMemory(_ redis: RedisClient) async throws -> AnyCodable? {
        guard let raw = try await redis.send(command: "LINDEX", with: [RESPValue(from: RedisKeys.redisMemSnapshot), RESPValue(from: 0)]).get().string,
              let data = raw.data(using: .utf8) else { return nil }
        return try? JSONDecoder().decode(AnyCodable.self, from: data)
    }

    // Redis 内存历史（仅汇总，不含 topKeys 详情）
    static func getRedisMemoryHistory(_ redis: RedisClient, limit: Int) async throws -> [AnyCodable] {
        let resp = try await redis.send(command: "LRANGE", with: [RESPValue(from: RedisKeys.redisMemSnapshot), RESPValue(from: 0), RESPValue(from: limit - 1)]).get()
        guard let arr = resp.array else { return [] }
        return arr.compactMap { item -> AnyCodable? in
            guard let raw = item.string, let data = raw.data(using: .utf8),
                  let full = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return nil }
            let summary: [String: Any] = [
                "snapshotAt": full["snapshotAt"] ?? "",
                "totalKeys": full["totalKeys"] ?? 0,
                "usedMemory": full["usedMemory"] ?? 0,
                "usedMemoryHuman": full["usedMemoryHuman"] ?? "",
                "sampledKeys": full["sampledKeys"] ?? 0,
            ]
            return AnyCodable(summary)
        }
    }
}

// 表大小快照行（DB 字段别名对齐）
struct TableSizeRow: Content {
    var id: Int
    var snapshotAt: Date?
    var tableName: String
    var tableRows: Int
    var dataSizeMb: Double
    var indexSizeMb: Double
}

// SHOW TABLE STATUS 列值类型不固定的小工具
func anyToInt(_ v: Any?) -> Int {
    if let i = v as? Int { return i }
    if let s = v as? String { return Int(s) ?? 0 }
    if let d = v as? Double { return Int(d) }
    return 0
}

func anyToDouble(_ v: Any?) -> Double {
    if let d = v as? Double { return d }
    if let i = v as? Int { return Double(i) }
    if let s = v as? String { return Double(s) ?? 0 }
    return 0
}

// N 天前 UTC "yyyy-MM-dd HH:mm:ss"
func utcStringDaysAgo(_ days: Int) -> String {
    let fmt = DateFormatter()
    fmt.locale = Locale(identifier: "en_US_POSIX")
    fmt.dateFormat = "yyyy-MM-dd HH:mm:ss"
    fmt.timeZone = TimeZone(identifier: "UTC")!
    return fmt.string(from: Date().addingTimeInterval(-Double(days) * 86400))
}

// 资源采集 cron 生命周期（后台 Task 每 60s tick；表大小每 6h 第 15 分，Redis 内存每小时第 30 分；分钟桶抢锁跨后端去重）
struct ResourceCronLifecycle: LifecycleHandler {
    func didBoot(_ application: Application) throws {
        ResourceCron.shared.start(application)
    }
    func shutdown(_ application: Application) {
        ResourceCron.shared.stop()
    }
}

final class ResourceCron: @unchecked Sendable {
    static let shared = ResourceCron()
    private var task: Task<Void, Never>?
    private init() {}

    func start(_ app: Application) {
        task = Task { [weak self] in
            // 对齐分钟边界
            let now = Date().timeIntervalSince1970
            let wait = 60.0 - now.truncatingRemainder(dividingBy: 60.0)
            try? await Task.sleep(nanoseconds: UInt64(wait * 1_000_000_000))
            while !Task.isCancelled {
                guard let self else { return }
                await self.tick(app)
                try? await Task.sleep(nanoseconds: 60 * 1_000_000_000)
            }
        }
        app.logger.info("[resource] 资源采集 cron 已启动")
    }

    func stop() { task?.cancel(); task = nil }

    private func tick(_ app: Application) async {
        let cal = Calendar(identifier: .gregorian)
        var c = cal; c.timeZone = TimeZone(identifier: "UTC")!
        let comps = c.dateComponents([.hour, .minute], from: Date())
        let hour = comps.hour ?? 0
        let minute = comps.minute ?? 0

        // 表大小：每 6 小时第 15 分（对齐 NestJS '0 15 */6 * * *'）
        if minute == 15 && hour % 6 == 0 {
            await runLocked(app, name: "resource.collectTableSizes") {
                try await MonResourceMonitorService.collectTableSizes(app)
            }
        }
        // Redis 内存：每小时第 30 分（对齐 NestJS '0 30 * * * *'）
        if minute == 30 {
            await runLocked(app, name: "resource.collectRedisMemory") {
                try await MonResourceMonitorService.collectRedisMemory(app)
            }
        }
    }

    // cron tracker 锁（qadmin:lock:cron:tracker:{name}，跨后端契约；TTL 2min，任务在同一分钟窗口触发故恰好执行一次）
    private func runLocked(_ app: Application, name: String, _ fn: () async throws -> Void) async {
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
