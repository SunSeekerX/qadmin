import Foundation
import Vapor

#if canImport(Glibc)
import Glibc
#elseif canImport(Darwin)
import Darwin
#endif

// 服务器资源监控服务（对齐 NestJS mon_server.service.ts）。
// Linux 容器内优先读 cgroup v2，降级整机 /proc；字段与 NestJS 逐字一致（数值字符串 2 位小数）。
// 非 Linux（macOS 本地开发）降级返回零值，不阻塞。
final class ServerService: @unchecked Sendable {
    static let shared = ServerService()
    private init() {}

    // CPU 采样基线（容器 CPU 使用率需两次采样差值）
    private var lastCpuSample: (ts: Double, userUsec: Double, systemUsec: Double)?
    private let sampleLock = NSLock()

    // ========== CPU ==========

    // 容器优先 cgroup 配额视角，降级整机
    func getCpu() async -> CpuInfo {
        if let cg = readCgroupCpu() {
            let now = Date().timeIntervalSince1970 * 1000
            var used = 0.0
            var sys = 0.0
            sampleLock.lock()
            if let last = lastCpuSample, now > last.ts {
                let denom = (now - last.ts) * 1000 * cg.quotaCores
                if denom > 0 {
                    used = max(0, min(100, (cg.userUsec - last.userUsec) / denom * 100))
                    sys = max(0, min(100, (cg.systemUsec - last.systemUsec) / denom * 100))
                }
            }
            lastCpuSample = (now, cg.userUsec, cg.systemUsec)
            sampleLock.unlock()
            let cores = (cg.quotaCores * 10).rounded() / 10
            return CpuInfo(
                brand: cpuBrand(),
                cpuNum: f2(cores), physicalCores: f2(cores),
                used: f2(used), sys: f2(sys), free: f2(max(0, 100 - used - sys)),
                scope: "container"
            )
        }
        // 整机：读 /proc/stat 两次差值
        let load = await hostCpuLoad()
        let n = Double(ProcessInfo.processInfo.activeProcessorCount)
        return CpuInfo(
            brand: cpuBrand(),
            cpuNum: f2(n), physicalCores: f2(n),
            used: f2(load.user), sys: f2(load.system), free: f2(max(0, 100 - load.user - load.system)),
            scope: "host"
        )
    }

    // ========== 内存 ==========

    func getMem() -> MemInfo {
        if let cg = readCgroupMemory() {
            let total = Double(cg.limit) / (1024 * 1024 * 1024)
            let used = Double(cg.used) / (1024 * 1024 * 1024)
            return MemInfo(total: f2(total), used: f2(used), free: f2(total - used),
                           usage: f2(total > 0 ? used / total * 100 : 0), scope: "container")
        }
        let mem = readMeminfo()
        let total = Double(mem.total) / (1024 * 1024 * 1024)
        let free = Double(mem.available) / (1024 * 1024 * 1024)
        let used = total - free
        return MemInfo(total: f2(total), used: f2(used), free: f2(free),
                       usage: f2(total > 0 ? used / total * 100 : 0), scope: "host")
    }

    // ========== 服务器信息 ==========

    func getSys() -> SysInfo {
        let info = ProcessInfo.processInfo
        var arch = "unknown"
        var sysname = "unknown"
        var uts = utsname()
        if uname(&uts) == 0 {
            arch = withUnsafeBytes(of: &uts.machine) { String(cString: $0.bindMemory(to: CChar.self).baseAddress!) }
            sysname = withUnsafeBytes(of: &uts.sysname) { String(cString: $0.bindMemory(to: CChar.self).baseAddress!) }
        }
        return SysInfo(computerName: info.hostName, osName: sysname, computerIp: firstIpv4(), osArch: arch)
    }

    // ========== 磁盘 ==========

    // 容器内典型只暴露根分区，KISS：用 statvfs 取根分区（对齐 NestJS len==0 fallback 根分区）
    func getSysFiles() -> [SysFileInfo] {
        var stat = statvfs()
        guard statvfs("/", &stat) == 0 else { return [] }
        let blockSize = Double(stat.f_frsize)
        let totalBytes = Double(stat.f_blocks) * blockSize
        let freeBytes = Double(stat.f_bfree) * blockSize
        let usedBytes = totalBytes - freeBytes
        let usage = totalBytes > 0 ? usedBytes / totalBytes * 100 : 0
        let g = 1024.0 * 1024 * 1024
        return [SysFileInfo(
            dirName: "/", sysTypeName: "rootfs", typeName: "/",
            total: f2(totalBytes / g), free: f2(freeBytes / g), used: f2(usedBytes / g), usage: f2(usage)
        )]
    }

    // ========== 进程信息 ==========

    func getNode() -> NodeInfo {
        let uptime = ProcessInfo.processInfo.systemUptime
        let days = Int(uptime / 86400)
        let hours = Int(uptime.truncatingRemainder(dividingBy: 86400) / 3600)
        let minutes = Int(uptime.truncatingRemainder(dividingBy: 3600) / 60)
        let args = CommandLine.arguments.joined(separator: " ")
        let cwd = FileManager.default.currentDirectoryPath
        return NodeInfo(
            title: "qadmin_server",
            version: "Swift/Vapor",
            uptime: "\(days)天\(hours)小时\(minutes)分钟",
            execPath: CommandLine.arguments.first ?? "",
            cwd: cwd, argv: args, loadAvg: loadAvg()
        )
    }

    // ========== 私有：cgroup / /proc 读取 ==========

    // cgroup v2 内存（used 扣 inactive_file，对齐 docker stats）
    private func readCgroupMemory() -> (used: Int, limit: Int)? {
        guard let maxRaw = readTrim("/sys/fs/cgroup/memory.max"), maxRaw != "max",
              let limit = Int(maxRaw), limit > 0,
              let currentRaw = readTrim("/sys/fs/cgroup/memory.current"), let current = Int(currentRaw) else { return nil }
        var inactiveFile = 0
        if let stat = try? String(contentsOfFile: "/sys/fs/cgroup/memory.stat", encoding: .utf8) {
            for line in stat.split(separator: "\n") where line.hasPrefix("inactive_file ") {
                inactiveFile = Int(line.dropFirst("inactive_file ".count)) ?? 0
            }
        }
        return (max(0, current - inactiveFile), limit)
    }

    // cgroup v2 CPU 配额核数 + 累计 user/system usec
    private func readCgroupCpu() -> (quotaCores: Double, userUsec: Double, systemUsec: Double)? {
        guard let maxRaw = readTrim("/sys/fs/cgroup/cpu.max") else { return nil }
        let parts = maxRaw.split(separator: " ")
        var quotaCores = Double(ProcessInfo.processInfo.activeProcessorCount)
        if let first = parts.first, first != "max", let quota = Double(first),
           parts.count > 1, let period = Double(parts[1]), period > 0 {
            quotaCores = quota / period
        }
        guard let statRaw = try? String(contentsOfFile: "/sys/fs/cgroup/cpu.stat", encoding: .utf8) else { return nil }
        var userUsec: Double?
        var systemUsec: Double?
        for line in statRaw.split(separator: "\n") {
            if line.hasPrefix("user_usec ") { userUsec = Double(line.dropFirst("user_usec ".count)) }
            if line.hasPrefix("system_usec ") { systemUsec = Double(line.dropFirst("system_usec ".count)) }
        }
        guard let u = userUsec, let s = systemUsec else { return nil }
        return (quotaCores, u, s)
    }

    // 整机 CPU：读 /proc/stat 两次（间隔 200ms）算 user/system 占比
    private func hostCpuLoad() async -> (user: Double, system: Double) {
        guard let a = readProcStat() else { return (0, 0) }
        try? await Task.sleep(nanoseconds: 200_000_000)
        guard let b = readProcStat() else { return (0, 0) }
        let totalDelta = Double(b.total - a.total)
        if totalDelta <= 0 { return (0, 0) }
        let user = Double((b.user + b.nice) - (a.user + a.nice)) / totalDelta * 100
        let system = Double(b.system - a.system) / totalDelta * 100
        return (max(0, user), max(0, system))
    }

    private func readProcStat() -> (user: Int, nice: Int, system: Int, total: Int)? {
        guard let raw = try? String(contentsOfFile: "/proc/stat", encoding: .utf8),
              let line = raw.split(separator: "\n").first(where: { $0.hasPrefix("cpu ") }) else { return nil }
        let nums = line.split(separator: " ").dropFirst().compactMap { Int($0) }
        guard nums.count >= 4 else { return nil }
        let user = nums[0], nice = nums[1], system = nums[2]
        let total = nums.reduce(0, +)
        return (user, nice, system, total)
    }

    private func readMeminfo() -> (total: Int, available: Int) {
        guard let raw = try? String(contentsOfFile: "/proc/meminfo", encoding: .utf8) else { return (0, 0) }
        var total = 0
        var available = 0
        for line in raw.split(separator: "\n") {
            if line.hasPrefix("MemTotal:") { total = (kbValue(line)) * 1024 }
            if line.hasPrefix("MemAvailable:") { available = (kbValue(line)) * 1024 }
        }
        return (total, available)
    }

    private func kbValue(_ line: Substring) -> Int {
        line.split(separator: " ").compactMap { Int($0) }.first ?? 0
    }

    private func loadAvg() -> [Double] {
        guard let raw = readTrim("/proc/loadavg") else { return [0, 0, 0] }
        let parts = raw.split(separator: " ").prefix(3).compactMap { Double($0) }
        return parts.isEmpty ? [0, 0, 0] : Array(parts)
    }

    private func cpuBrand() -> String {
        if let raw = try? String(contentsOfFile: "/proc/cpuinfo", encoding: .utf8) {
            for line in raw.split(separator: "\n") where line.hasPrefix("model name") {
                if let idx = line.firstIndex(of: ":") { return String(line[line.index(after: idx)...]).trimmingCharacters(in: .whitespaces) }
            }
        }
        return "unknown"
    }

    private func firstIpv4() -> String {
        var address = "127.0.0.1"
        var ifaddr: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&ifaddr) == 0, let first = ifaddr else { return address }
        defer { freeifaddrs(ifaddr) }
        var ptr: UnsafeMutablePointer<ifaddrs>? = first
        while let cur = ptr {
            if let sa = cur.pointee.ifa_addr, sa.pointee.sa_family == sa_family_t(AF_INET) {
                let name = String(cString: cur.pointee.ifa_name)
                if name != "lo" {
                    var addr = sockaddr_in()
                    memcpy(&addr, sa, MemoryLayout<sockaddr_in>.size)
                    let ip = String(cString: inet_ntoa(addr.sin_addr))
                    if ip != "0.0.0.0" { address = ip; break }
                }
            }
            ptr = cur.pointee.ifa_next
        }
        return address
    }

    private func readTrim(_ path: String) -> String? {
        guard let raw = try? String(contentsOfFile: path, encoding: .utf8) else { return nil }
        return raw.trimmingCharacters(in: .whitespacesAndNewlines)
    }

    // 数值 → 2 位小数字符串（对齐 NestJS toFixed(2)）
    private func f2(_ v: Double) -> String { String(format: "%.2f", v) }
}

// ========== 出参（对齐 NestJS server 接口结构）==========

struct CpuInfo: Content {
    var brand: String
    var cpuNum: String
    var physicalCores: String
    var used: String
    var sys: String
    var free: String
    var scope: String
}

struct MemInfo: Content {
    var total: String
    var used: String
    var free: String
    var usage: String
    var scope: String
}

struct SysInfo: Content {
    var computerName: String
    var osName: String
    var computerIp: String
    var osArch: String
}

struct SysFileInfo: Content {
    var dirName: String
    var sysTypeName: String
    var typeName: String
    var total: String
    var free: String
    var used: String
    var usage: String
}

struct NodeInfo: Content {
    var title: String
    var version: String
    var uptime: String
    var execPath: String
    var cwd: String
    var argv: String
    var loadAvg: [Double]
}

struct ServerDataVO: Content {
    var cpu: CpuInfo
    var mem: MemInfo
    var sys: SysInfo
    var sysFiles: [SysFileInfo]
    var node: NodeInfo
}
