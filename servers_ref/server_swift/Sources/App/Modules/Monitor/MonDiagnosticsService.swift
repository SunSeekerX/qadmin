import Foundation
import Redis
import SQLKit
import Vapor

#if canImport(Glibc)
import Glibc
// Glibc 下 RUSAGE_SELF 为 __rusage_who 枚举，getrusage 形参要 Int32
private let rusageSelf: Int32 = RUSAGE_SELF.rawValue
#elseif canImport(Darwin)
import Darwin
private let rusageSelf: Int32 = RUSAGE_SELF
#endif

// 系统性能诊断服务（对齐 NestJS mon_diagnostics.service.ts）。
// 注意：Swift 不在 PROFILEABLE_LANGS（CPU profiling 是 V8/pprof 专属），cpu-profile 一律返回「不支持采样」。
// realtime/report 提供进程级实测指标（进程 CPU%/内存/uptime）+ Redis 慢日志。diag key 存 sys_config。
enum MonDiagnosticsService {
    static let lang = "swift"
    private static let diagKeyConfig = "mon_diag_api_key"

    // ========== CPU 采样（不支持）==========

    // Swift 无进程内 CPU profiler，直接返回不支持（对齐 NestJS PROFILEABLE_LANGS 排除 swift 的语义）
    static func cpuProfileUnsupported() -> AnyCodable {
        AnyCodable([
            "workerId": workerId(),
            "lang": lang,
            "pid": Int(ProcessInfo.processInfo.processIdentifier),
            "error": "\(lang) 暂不支持采样",
        ] as [String: Any])
    }

    // ========== 实时运行指标（1 秒窗口实测）==========

    static func getRealtimeStats() async -> RealtimeStatsVO {
        let cpuStart = processCpuSeconds()
        let t0 = Date().timeIntervalSince1970
        try? await Task.sleep(nanoseconds: 1_000_000_000)
        let cpuEnd = processCpuSeconds()
        let elapsed = Date().timeIntervalSince1970 - t0
        let cpuPercent = elapsed > 0 ? (cpuEnd - cpuStart) / elapsed * 100 : 0
        let rss = processRss()
        return RealtimeStatsVO(
            workerId: workerId(),
            pid: Int(ProcessInfo.processInfo.processIdentifier),
            uptimeSec: Int(ProcessInfo.processInfo.systemUptime),
            cpuPercent: (cpuPercent * 10).rounded() / 10,
            eventLoopUtilization: 0, // Swift 无事件循环利用率口径（NestJS ELU 专属），透传 0
            memory: RealtimeMemory(rss: rss, heapUsed: rss, heapTotal: rss, external: 0)
        )
    }

    // ========== Redis 慢日志 ==========

    static func getRedisSlowLog(_ redis: RedisClient, count: Int) async -> [RedisSlowLogEntry] {
        do {
            let resp = try await redis.send(command: "SLOWLOG", with: [RESPValue(from: "GET"), RESPValue(from: String(count))]).get()
            guard let entries = resp.array else { return [] }
            return entries.compactMap { entry in
                guard let parts = entry.array, parts.count >= 4 else { return nil }
                let cmd = parts[3].array?.compactMap { $0.string }.joined(separator: " ") ?? (parts[3].string ?? "")
                return RedisSlowLogEntry(
                    id: parts[0].int ?? 0,
                    timestamp: parts[1].int ?? 0,
                    durationUs: parts[2].int ?? 0,
                    command: cmd
                )
            }
        } catch {
            Logger(label: "diag").warning("Redis SLOWLOG 获取失败: \(error)")
            return []
        }
    }

    // ========== AI 诊断报告 ==========

    static func getAiReport(_ redis: RedisClient) async -> AiReportVO {
        let realtime = await getRealtimeStats()
        let slowLog = await getRedisSlowLog(redis, count: 20)
        return AiReportVO(
            generatedAt: ISO8601DateFormatter().string(from: Date()),
            realtime: realtime,
            redisSlowLog: slowLog,
            hint: "Swift 后端不支持 CPU 采样；realtime 为进程级实测，慢查询定位以 MySQL/Redis 服务端为准"
        )
    }

    // ========== AI 诊断 Key（sys_config）==========

    static func getDiagKey(_ sql: SQLDatabase) async throws -> String? {
        let row = try await sql.raw("SELECT config_value AS v FROM sys_config WHERE config_key = \(bind: diagKeyConfig) LIMIT 1").first()
        let value = try row?.decode(column: "v", as: String?.self) ?? nil
        return (value?.isEmpty == false) ? value : nil
    }

    static func regenerateDiagKey(_ sql: SQLDatabase) async throws -> String {
        let key = "diag_" + randomHex(24)
        let now = utcNowString()
        let exists = try await sql.raw("SELECT config_id FROM sys_config WHERE config_key = \(bind: diagKeyConfig) LIMIT 1").first() != nil
        if exists {
            _ = try await sql.raw("UPDATE sys_config SET config_value = \(bind: key), update_time = \(bind: now) WHERE config_key = \(bind: diagKeyConfig)").all()
        } else {
            _ = try await sql.raw("INSERT INTO sys_config (config_name, config_key, config_value, config_type, remark, create_time, update_time) VALUES (\(bind: "AI 诊断接口访问 Key"), \(bind: diagKeyConfig), \(bind: key), \(bind: "N"), \(bind: "持有者可免登录访问 /monitor/diag/*"), \(bind: now), \(bind: now))").all()
        }
        return key
    }

    // 公开通道校验：未开启则 404（不暴露端点存在）；Key 无效/未配置则 401
    static func assertDiagKey(_ sql: SQLDatabase, key: String?, lang: String) async throws {
        if !Env.shared.monDiagPublicEnabled { throw bizError("NOT_FOUND", lang: lang) }
        let expected = try await getDiagKey(sql)
        guard let expected, let key, key == expected else { throw bizError("SESSION_EXPIRED", lang: lang) }
    }

    // ========== 私有：进程指标 ==========

    static func workerId() -> String {
        "\(lang)_\(ProcessInfo.processInfo.hostName)_\(ProcessInfo.processInfo.processIdentifier)"
    }

    // 进程累计 CPU 秒（user+system）：Linux 读 /proc/self/stat，其它用 rusage
    private static func processCpuSeconds() -> Double {
        #if canImport(Glibc)
        if let raw = try? String(contentsOfFile: "/proc/self/stat", encoding: .utf8) {
            // utime(14) stime(15) 在以 ')' 分隔的命令名之后
            if let close = raw.lastIndex(of: ")") {
                let fields = raw[raw.index(after: close)...].split(separator: " ")
                // fields[11]=utime fields[12]=stime（0 基，跳过命令名后的 state）
                if fields.count > 12, let utime = Double(fields[11]), let stime = Double(fields[12]) {
                    let hz = Double(sysconf(Int32(_SC_CLK_TCK)))
                    if hz > 0 { return (utime + stime) / hz }
                }
            }
        }
        #endif
        var usage = rusage()
        getrusage(rusageSelf, &usage)
        let u = Double(usage.ru_utime.tv_sec) + Double(usage.ru_utime.tv_usec) / 1_000_000
        let s = Double(usage.ru_stime.tv_sec) + Double(usage.ru_stime.tv_usec) / 1_000_000
        return u + s
    }

    // 进程 RSS 字节
    private static func processRss() -> Int {
        #if canImport(Glibc)
        if let raw = try? String(contentsOfFile: "/proc/self/statm", encoding: .utf8) {
            let fields = raw.split(separator: " ")
            if fields.count > 1, let residentPages = Int(fields[1]) {
                let pageSize = Int(sysconf(Int32(_SC_PAGESIZE)))
                return residentPages * pageSize
            }
        }
        #endif
        var usage = rusage()
        getrusage(rusageSelf, &usage)
        // macOS ru_maxrss 为字节，Linux 为 KB
        #if canImport(Darwin)
        return Int(usage.ru_maxrss)
        #else
        return Int(usage.ru_maxrss) * 1024
        #endif
    }

    private static func randomHex(_ bytes: Int) -> String {
        (0..<bytes).map { _ in String(format: "%02x", Int.random(in: 0...255)) }.joined()
    }
}

// ========== 出参 ==========

struct RealtimeMemory: Content {
    var rss: Int
    var heapUsed: Int
    var heapTotal: Int
    var external: Int
}

struct RealtimeStatsVO: Content {
    var workerId: String
    var pid: Int
    var uptimeSec: Int
    var cpuPercent: Double
    var eventLoopUtilization: Double
    var memory: RealtimeMemory
}

struct RedisSlowLogEntry: Content {
    var id: Int
    var timestamp: Int
    var durationUs: Int
    var command: String
}

struct AiReportVO: Content {
    var generatedAt: String
    var realtime: RealtimeStatsVO
    var redisSlowLog: [RedisSlowLogEntry]
    var hint: String
}

struct DiagKeyVO: Content {
    var key: String?
}
