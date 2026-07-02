import Foundation

// Cron 表达式归一化 + 分钟粒度匹配（对齐 NestJS normalizeCron/isDueAt、Go cron_match.go）。
// Swift 无 cron-parser 依赖，自实现 Vixie cron 语义匹配，按业务时区墙钟判定。
enum CronMatch {
    private static var bizLoc: TimeZone { TimeZone(identifier: Env.shared.bizTimezone) ?? TimeZone(identifier: "UTC")! }

    // Quartz 6/7 段去秒段取标准 5 段；'?' 换 '*'
    static func normalize(_ expr: String) -> String {
        let parts = expr.trimmingCharacters(in: .whitespaces).split(whereSeparator: { $0 == " " || $0 == "\t" }).map(String.init)
        let five = parts.count >= 6 ? Array(parts[1..<6]) : parts
        return five.map { $0 == "?" ? "*" : $0 }.joined(separator: " ")
    }

    // 标准 5 段表达式在给定时刻(按业务时区墙钟)是否到点（分钟粒度）
    // dom/dow 都受限时取并集（Vixie cron 语义，对齐 cron-parser）
    static func matchesMinute(_ expr5: String, at date: Date) -> Bool {
        let fields = expr5.split(separator: " ").map(String.init)
        guard fields.count == 5 else { return false }

        var cal = Calendar(identifier: .gregorian)
        cal.timeZone = bizLoc
        let comp = cal.dateComponents([.minute, .hour, .day, .month, .weekday], from: date)
        guard let minute = comp.minute, let hour = comp.hour,
              let day = comp.day, let month = comp.month, let weekday = comp.weekday else { return false }
        // Calendar weekday：1=周日..7=周六；cron dow：0=周日..6=周六
        let dow = weekday - 1

        if !matchField(fields[0], minute, 0, 59) { return false }
        if !matchField(fields[1], hour, 0, 23) { return false }
        if !matchField(fields[3], month, 1, 12) { return false }

        let domField = fields[2]
        let dowField = fields[4]
        let domOK = matchField(domField, day, 1, 31)
        let dowOK = matchDow(dowField, dow)
        if domField != "*" && dowField != "*" {
            return domOK || dowOK
        }
        return domOK && dowOK
    }

    // 支持 * / a / a-b / */n / a-b/n / 逗号列表
    private static func matchField(_ field: String, _ value: Int, _ min: Int, _ max: Int) -> Bool {
        if field == "*" { return true }
        for part in field.split(separator: ",").map(String.init) {
            if matchRange(part, value, min, max) { return true }
        }
        return false
    }

    private static func matchRange(_ part: String, _ value: Int, _ min: Int, _ max: Int) -> Bool {
        var step = 1
        var rangePart = part
        if let slashIdx = part.firstIndex(of: "/") {
            guard let s = Int(part[part.index(after: slashIdx)...]), s > 0 else { return false }
            step = s
            rangePart = String(part[..<slashIdx])
        }
        var lo = min
        var hi = max
        if rangePart == "*" {
            // */n：全域按步长
        } else if rangePart.contains("-") {
            let dashParts = rangePart.split(separator: "-", maxSplits: 1).map(String.init)
            guard dashParts.count == 2, let a = Int(dashParts[0]), let b = Int(dashParts[1]) else { return false }
            lo = a
            hi = b
        } else {
            guard let v = Int(rangePart) else { return false }
            // 单值无步长：精确匹配；带步长(如 5/15)：从 v 起按步长到 max
            if step == 1 { return v == value }
            lo = v
        }
        if value < lo || value > hi { return false }
        return (value - lo) % step == 0
    }

    // 周几匹配，7 与 0 都表示周日
    private static func matchDow(_ field: String, _ dow: Int) -> Bool {
        if field == "*" { return true }
        if matchField(field, dow, 0, 7) { return true }
        // 周日额外按 7 匹配一次（兼容 cron 的 7=周日写法）
        return dow == 0 && matchField(field, 7, 0, 7)
    }
}
