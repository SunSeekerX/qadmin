import Foundation
import Redis
import SQLKit
import Vapor

// 仪表盘聚合服务（对齐 NestJS mon_dashboard.service.ts）。
// MySQL 状态（SHOW STATUS/VARIABLES）+ Redis 状态（INFO 解析）。
// 聚合端点逐子系统容错由 controller 负责（单子系统失败不拖垮整盘）。
enum MonDashboardService {
    // ========== MySQL 状态 ==========

    static func getMysqlStatus(_ sql: SQLDatabase) async throws -> MysqlStatusVO {
        let version = try await sql.raw("SELECT VERSION() AS version").first()?.decode(column: "version", as: String.self) ?? "Unknown"
        let uptime = try await statusValue(sql, "Uptime").flatMap { Int($0) } ?? 0
        let connections = try await statusValue(sql, "Threads_connected").flatMap { Int($0) } ?? 0
        let maxConnections = try await variableValue(sql, "max_connections").flatMap { Int($0) } ?? 0
        let threadsRunning = try await statusValue(sql, "Threads_running").flatMap { Int($0) } ?? 0
        let queries = try await statusValue(sql, "Questions").flatMap { Int($0) } ?? 0
        let slowQueries = try await statusValue(sql, "Slow_queries").flatMap { Int($0) } ?? 0
        let tableCount = try await sql.raw("SELECT COUNT(*) AS count FROM information_schema.tables WHERE table_schema = DATABASE()")
            .first()?.decode(column: "count", as: Int.self) ?? 0

        let days = uptime / 86400
        let hours = (uptime % 86400) / 3600
        let minutes = (uptime % 3600) / 60
        return MysqlStatusVO(
            version: version,
            uptime: "\(days)天\(hours)小时\(minutes)分钟",
            uptimeSeconds: uptime,
            connections: connections, maxConnections: maxConnections, threadsRunning: threadsRunning,
            queries: queries, slowQueries: slowQueries, tableCount: tableCount
        )
    }

    // ========== Redis 状态 ==========

    static func getRedisInfo(_ redis: RedisClient) async throws -> DashboardRedisVO {
        let info = try await RedisInfoUtil.info(redis)
        let dbSize = try await RedisInfoUtil.dbsize(redis)
        return DashboardRedisVO(
            dbSize: dbSize,
            commandStats: [
                .init(name: "命中成功", value: Int(info["keyspace_hits"] ?? "0") ?? 0),
                .init(name: "命中失败", value: Int(info["keyspace_misses"] ?? "0") ?? 0),
            ],
            info: DashboardRedisInfo(
                redis_version: info["redis_version"] ?? "",
                redis_mode: info["redis_mode"] ?? "",
                tcp_port: info["tcp_port"] ?? "",
                connected_clients: info["connected_clients"] ?? "",
                uptime_in_days: info["uptime_in_days"] ?? "",
                used_memory_human: info["used_memory_human"] ?? "",
                used_cpu_user_children: info["used_cpu_user_children"] ?? "",
                maxmemory_human: info["maxmemory_human"] ?? "0B",
                aof_enabled: info["aof_enabled"] ?? "",
                rdb_last_bgsave_status: info["rdb_last_bgsave_status"] ?? "",
                instantaneous_input_kbps: info["instantaneous_input_kbps"] ?? "",
                instantaneous_output_kbps: info["instantaneous_output_kbps"] ?? ""
            )
        )
    }

    private static func statusValue(_ sql: SQLDatabase, _ name: String) async throws -> String? {
        try await sql.raw("SHOW STATUS LIKE \(bind: name)").first()?.decode(column: "Value", as: String.self)
    }

    private static func variableValue(_ sql: SQLDatabase, _ name: String) async throws -> String? {
        try await sql.raw("SHOW VARIABLES LIKE \(bind: name)").first()?.decode(column: "Value", as: String.self)
    }
}

struct MysqlStatusVO: Content {
    var version: String
    var uptime: String
    var uptimeSeconds: Int
    var connections: Int
    var maxConnections: Int
    var threadsRunning: Int
    var queries: Int
    var slowQueries: Int
    var tableCount: Int
}

struct DashboardRedisInfo: Content {
    var redis_version: String
    var redis_mode: String
    var tcp_port: String
    var connected_clients: String
    var uptime_in_days: String
    var used_memory_human: String
    var used_cpu_user_children: String
    var maxmemory_human: String
    var aof_enabled: String
    var rdb_last_bgsave_status: String
    var instantaneous_input_kbps: String
    var instantaneous_output_kbps: String
}

struct DashboardRedisVO: Content {
    var dbSize: Int
    var commandStats: [DashboardCommandStat]
    var info: DashboardRedisInfo
}

struct DashboardCommandStat: Content {
    var name: String
    var value: Int
}
