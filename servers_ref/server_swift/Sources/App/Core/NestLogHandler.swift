import Foundation
import Logging

// 统一日志格式化器（swift-log 自定义 LogHandler，sink 方案：保留级别、免逐调用点迁移）。
// 对齐 llysc/NestJS 与 server_go/pkg/logger/nest_encoder.go、server_rust/crates/core/src/pretty_log.rs、
// servers_ref/server_csharp/src/common/nest_log_formatter.cs 的行格式：
//   [Swift] PID  - YYYY/MM/DD HH:mm:ss  LEVEL [ctx] message
// 空格严格：'[Swift] ' + PID + '  - ' + 时间 + '  ' + LEVEL(5字符) + ' [' + ctx + '] ' + message
//
// LEVEL 固定 5 字符右对齐（swift-log 级别 → 文本）：
//   trace→TRACE  debug→DEBUG  info/notice→'  LOG'(前导两空格)  warning→' WARN'  error→ERROR  critical→FATAL
// 时间为业务时区墙钟（Env.shared.bizTimezone，与 BizTime/CronMatch 同源；进程 TZ 恒 UTC）。
// warning 及以上写 stderr，其余写 stdout（entrypoint 已 tee 落盘轮转，不在此处理轮转）。
// ctx 取 label 最后一段（Vapor 默认 label 形如 codes.vapor.application / codes.vapor.request）；空则 App。
// metadata 以 ' key=value' 追加到行尾（按 key 排序），无则不加。
//
// 线程安全：LogHandler.log 会被多线程并发调用。DateFormatter 与 FileHandle 均非并发安全，统一收口到
// LogSink（单例 + NSLock）：格式化时间与写出各在锁内完成，且整行（含换行）一次 write，
// 保证 DateFormatter 状态安全且日志行不交错。NestLogHandler 自身只含值类型存储（Sendable）。
struct NestLogHandler: LogHandler {
    let label: String
    var logLevel: Logger.Level
    var metadata: Logger.Metadata = [:]

    init(label: String) {
        self.label = label
        self.logLevel = NestLogHandler.defaultLogLevel
    }

    subscript(metadataKey key: String) -> Logger.Metadata.Value? {
        get { metadata[key] }
        set { metadata[key] = newValue }
    }

    func log(
        level: Logger.Level,
        message: Logger.Message,
        metadata: Logger.Metadata?,
        source: String,
        file: String,
        function: String,
        line: UInt
    ) {
        let time = LogSink.shared.formattedNow()
        var merged = self.metadata
        if let metadata, !metadata.isEmpty { merged.merge(metadata) { _, new in new } }
        let suffix = NestLogHandler.renderMetadata(merged)
        let ctx = NestLogHandler.shortContext(label)
        let output = "[Swift] \(LogSink.pid)  - \(time)  \(NestLogHandler.levelText(level)) [\(ctx)] \(message.description)\(suffix)\n"
        LogSink.shared.write(output, toStderr: level >= .warning)
    }

    // ===== 纯函数辅助 =====

    // LOG_LEVEL 环境变量（默认 info）；非法值回退 info。Logger.Level 原始值为小写级别名
    private static let defaultLogLevel: Logger.Level = {
        guard let raw = ProcessInfo.processInfo.environment["LOG_LEVEL"]?.lowercased(),
              let level = Logger.Level(rawValue: raw) else { return .info }
        return level
    }()

    // 级别 → 5 字符右对齐文本（info/notice 同映射 '  LOG'）
    private static func levelText(_ level: Logger.Level) -> String {
        switch level {
        case .trace: return "TRACE"
        case .debug: return "DEBUG"
        case .info, .notice: return "  LOG"
        case .warning: return " WARN"
        case .error: return "ERROR"
        case .critical: return "FATAL"
        }
    }

    // label 末段作 ctx（对齐 rust short_target / csharp SourceContext 末段）；空则 App
    private static func shortContext(_ label: String) -> String {
        let seg = label.split(separator: ".").last.map(String.init) ?? label
        return seg.isEmpty ? "App" : seg
    }

    // metadata → ' key=value key2=value2'（按 key 排序）；空则空串
    private static func renderMetadata(_ metadata: Logger.Metadata) -> String {
        if metadata.isEmpty { return "" }
        let pairs = metadata.sorted { $0.key < $1.key }.map { "\($0.key)=\($0.value)" }
        return " " + pairs.joined(separator: " ")
    }
}

// 日志落地收口：DateFormatter 与 stdout/stderr 写出的线程安全边界。
// @unchecked Sendable：所有可变状态（DateFormatter）访问均在 lock 内，对外并发安全（对齐本仓库既有
// @unchecked Sendable 用法，如 JobService/MonClickHouseService）。
private final class LogSink: @unchecked Sendable {
    static let shared = LogSink()
    static let pid = ProcessInfo.processInfo.processIdentifier

    private let lock = NSLock()
    private let clock: DateFormatter

    private init() {
        let fmt = DateFormatter()
        fmt.locale = Locale(identifier: "en_US_POSIX")
        fmt.dateFormat = "yyyy/MM/dd HH:mm:ss"
        fmt.timeZone = TimeZone(identifier: Env.shared.bizTimezone) ?? TimeZone(identifier: "UTC")!
        self.clock = fmt
    }

    // 业务时区墙钟 yyyy/MM/dd HH:mm:ss（锁内格式化，DateFormatter 非线程安全）
    func formattedNow() -> String {
        lock.lock(); defer { lock.unlock() }
        return clock.string(from: Date())
    }

    // 整行一次写出（锁内，防多线程日志行交错）；warning+ → stderr，其余 → stdout
    func write(_ text: String, toStderr: Bool) {
        guard let data = text.data(using: .utf8) else { return }
        lock.lock(); defer { lock.unlock() }
        let handle = toStderr ? FileHandle.standardError : FileHandle.standardOutput
        try? handle.write(contentsOf: data)
    }
}
