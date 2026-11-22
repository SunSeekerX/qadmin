import Foundation
#if canImport(CoreFoundation)
import CoreFoundation
#endif
enum FrontendPerformanceValidationError: Error { case invalid(String) }

// Same bounded wire contract as qadmin Go/Nest/Rust; diagnostics are never business state.
enum FrontendPerformanceRules {
    static func isBoolean(_ n:NSNumber)->Bool {
        #if canImport(CoreFoundation)
        return CFGetTypeID(n)==CFBooleanGetTypeID()
        #else
        return String(cString:n.objCType)=="c"
        #endif
    }
    static let metrics = ["LCP", "INP", "CLS", "FCP", "TTFB", "route_ready", "action", "http", "longtask", "loaf", "dom_nodes", "vue_components"]
    static func invalid(_ message: String) -> FrontendPerformanceValidationError { .invalid(message) }
    static func text(_ value: Any?, _ max: Int, empty: Bool = false) throws -> String {
        guard let value = value as? String, (empty || !value.isEmpty), value.utf8.count <= max,
              !value.unicodeScalars.contains(where: { $0.value < 32 || $0.value == 127 }) else { throw invalid("文本字段无效") }
        return value
    }
    static func identifier(_ value: Any?, _ max: Int, empty: Bool = false) throws -> String {
        let value = try text(value, max, empty: empty)
        guard value.isEmpty || value.range(of: "^[A-Za-z0-9][A-Za-z0-9_.:-]*$", options: .regularExpression) != nil else { throw invalid("标识字段无效") }
        return value
    }
    static func number(_ value: Any?, _ min: Double, _ max: Double, integer: Bool = false) throws -> Double {
        guard let boxed = value as? NSNumber, !isBoolean(boxed) else { throw invalid("数字字段无效") }
        // JSONSerialization may create NSDecimalNumber; its doubleValue can round twice.
        let n = Double(boxed.stringValue) ?? boxed.doubleValue
        guard n.isFinite, n >= min, n <= max, !integer || n.rounded() == n else { throw invalid("数字字段超出范围") }
        return n
    }
    static func boolean(_ value: Any?) throws -> Bool {
        guard let n = value as? NSNumber, isBoolean(n) else { throw invalid("布尔字段无效") }
        return n.boolValue
    }
    static func origin(_ input: String) throws -> String {
        guard let url = URLComponents(string: input), let scheme = url.scheme?.lowercased(), ["http", "https"].contains(scheme),
              let host = url.host?.lowercased(), url.user == nil, url.password == nil, url.query == nil, url.fragment == nil,
              url.path.isEmpty || url.path == "/" else { throw invalid("来源必须是 HTTP(S) Origin") }
        let hostname = host.contains(":") && !host.hasPrefix("[") ? "[\(host)]" : host
        let port = url.port.map { (scheme == "https" && $0 == 443 || scheme == "http" && $0 == 80) ? "" : ":\($0)" } ?? ""
        return "\(scheme)://\(hostname)\(port)"
    }
    static func defaultConfig() -> [String: Any] {
        ["enabled": true, "projects": [["id": "qadmin", "name": "qadmin", "enabled": true, "origins": [String]()]],
         "alerts": ["enabled": true, "minSamples": 20, "windowMinutes": 15, "consecutiveWindows": 2,
                    "thresholds": ["INP": 200.0, "LCP": 2500.0, "CLS": 0.1, "route_ready": 2000.0, "action": 1000.0, "http": 2000.0]]]
    }
    static func config(_ input: [String: Any]) throws -> [String: Any] {
        let enabled = try boolean(input["enabled"])
        guard let rows = input["projects"] as? [[String: Any]], !rows.isEmpty, rows.count <= 32,
              let alerts = input["alerts"] as? [String: Any], let thresholds = alerts["thresholds"] as? [String: Any] else { throw invalid("配置无效") }
        var ids = Set<String>()
        let projects = try rows.map { row -> [String: Any] in
            let id = try identifier(row["id"], 64)
            guard ids.insert(id).inserted, let origins = row["origins"] as? [String], origins.count <= 20 else { throw invalid("项目或来源无效") }
            var seen = Set<String>(); let normalized = try origins.map { try origin(text($0, 256)) }.filter { seen.insert($0).inserted }
            return ["id": id, "name": try text(row["name"], 128), "enabled": try boolean(row["enabled"]), "origins": normalized]
        }
        var values: [String: Double] = [:]
        for (key, value) in thresholds { guard metrics.contains(key) else { throw invalid("指标无效") }; values[key] = try number(value, 0.000001, 86400000) }
        return ["enabled": enabled, "projects": projects, "alerts": ["enabled": try boolean(alerts["enabled"]), "minSamples": Int(try number(alerts["minSamples"], 2, 100000, integer: true)), "windowMinutes": Int(try number(alerts["windowMinutes"], 5, 60, integer: true)), "consecutiveWindows": Int(try number(alerts["consecutiveWindows"], 2, 4, integer: true)), "thresholds": values]]
    }
    static func originAllowed(_ config: [String: Any], project: String?, supplied: String, own: String) -> Bool {
        guard config["enabled"] as? Bool == true, let normalized = try? origin(supplied), let rows = config["projects"] as? [[String: Any]] else { return false }
        return rows.contains { row in
            guard row["enabled"] as? Bool == true, project == nil || row["id"] as? String == project else { return false }
            let origins = row["origins"] as? [String] ?? []
            return origins.isEmpty ? normalized == (try? origin(own)) : origins.contains(normalized)
        }
    }
    static func metadata(_ value: Any?, numeric: Bool) throws -> [String: Any] {
        if value == nil || value is NSNull { return [:] }
        guard let fields = value as? [String: Any], fields.count <= (numeric ? 12 : 16), try JSONSerialization.data(withJSONObject: fields).count <= 4096 else { throw invalid("附加字段无效") }
        for (key, value) in fields {
            _ = try identifier(key, 64)
            if numeric { _ = try number(value, 0, 86400000) }
            else if let n = value as? NSNumber, !isBoolean(n) { _ = try number(n, -86400000, 86400000) }
            else if !(value is NSNumber) { _ = try text(value, 256, empty: true) }
        }
        return fields
    }
    static func batch(_ input: [String: Any], now: Double = Date().timeIntervalSince1970 * 1000) throws -> [String: Any] {
        var result: [String: Any] = [:]
        for (key, limit) in [("project", 64), ("app", 32), ("environment", 32), ("sessionId", 128)] { result[key] = try identifier(input[key], limit) }
        result["release"] = try text(input["release"], 128, empty: true)
        guard let events = input["events"] as? [[String: Any]], !events.isEmpty, events.count <= 50 else { throw invalid("事件须为 1–50 条") }
        var ids = Set<String>()
        result["events"] = try events.map { event -> [String: Any] in
            let id = try identifier(event["id"], 128)
            guard ids.insert(id).inserted, let metric = event["metric"] as? String, metrics.contains(metric), let sample = event["sampleClass"] as? String, ["baseline", "diagnostic"].contains(sample), let device = event["device"] as? String, ["desktop", "mobile", "tablet", "unknown"].contains(device) else { throw invalid("事件指标、设备或 ID 无效") }
            let occurred = try number(event["occurredAt"], now - 29 * 86400000, now + 60000, integer: true)
            let route = try text(event["route"], 256)
            guard route.hasPrefix("/"), !route.contains("?"), !route.contains("#") else { throw invalid("路由必须为模板") }
            let caps = event["capabilities"] as? [String] ?? []
            guard (event["capabilities"] == nil || event["capabilities"] is NSNull || event["capabilities"] is [String]), caps.count <= 20 else { throw invalid("浏览器能力无效") }
            for cap in caps { _ = try text(cap, 64) }
            var row: [String: Any] = ["id": id, "metric": metric, "occurredAt": occurred, "updatedAt": try number(event["updatedAt"], occurred, now + 60000, integer: true), "value": try number(event["value"], 0, 86400000), "sampleClass": sample, "sampleRate": try number(event["sampleRate"], Double.leastNonzeroMagnitude, 1), "device": device, "browser": try identifier(event["browser"], 32), "route": route, "capabilities": caps]
            for key in ["action", "requestId", "traceId"] { row[key] = try identifier(event[key] is NSNull ? "" : event[key] ?? "", 128, empty: true) }
            row["pageSize"] = try number(event["pageSize"] is NSNull ? 0 : event["pageSize"] ?? 0, 0, 1000, integer: true)
            row["status"] = try number(event["status"] is NSNull ? 0 : event["status"] ?? 0, 0, 65535, integer: true)
            row["durationParts"] = try metadata(event["durationParts"], numeric: true); row["attribution"] = try metadata(event["attribution"], numeric: false)
            return row
        }
        return result
    }
    static func query(_ input: [String:String]) throws -> [String: String] {
        var values=input.filter{!$0.value.isEmpty}
        values["project"] = values["project"] ?? "qadmin"; values["environment"] = values["environment"] ?? "production"
        for (key, fallback, maximum) in [("hours", 24, 4320), ("page", 1, 10000), ("limit", 50, 1000)] { guard let n = Int(values[key] ?? String(fallback)), n > 0, n <= maximum else { throw invalid("分页/范围无效") }; values[key] = String(n) }
        if let size = values["pageSize"] { guard let n = Int(size), (0...1000).contains(n) else { throw invalid("分页大小无效") } }
        for (key, limit) in [("project", 64), ("app", 32), ("environment", 32), ("browser", 32), ("action", 128)] { if let v = values[key] { _ = try identifier(v, limit) } }
        for key in ["route", "release"] { if let v = values[key] { _ = try text(v, key == "route" ? 256 : 128) } }
        for (key, allowed) in [("metric", metrics), ("device", ["desktop", "mobile", "tablet", "unknown"]), ("sampleClass", ["baseline", "diagnostic"]), ("order", ["asc", "desc"]), ("state", ["healthy", "breach"])] { if let v = values[key], !allowed.contains(v) { throw invalid("筛选值无效") } }
        return values
    }
}
