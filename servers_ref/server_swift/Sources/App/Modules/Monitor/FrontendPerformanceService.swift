import Foundation
import Crypto
import Redis
import SQLKit
import Vapor

actor FrontendPerformanceService {
    static let shared = FrontendPerformanceService()
    typealias Row = [String: Any]
    static let dimensions = ["project", "app", "environment", "release", "route", "action", "metric", "device", "browser", "page_size"]
    static let bucket = "if(value=0,0,1+toUInt32(floor(log(1+value*if(metric='CLS',1000,1))/log(1.01))))"
    static var dims: String { dimensions.map { "`\($0)`" }.joined(separator: ",") }
    private var cached: Row?
    private var cacheAt = Date.distantPast
    static func n(_ row: Row, _ key: String) -> Double { Double((row[key] as? NSNumber)?.stringValue ?? row[key] as? String ?? "") ?? 0 }
    static func s(_ row: Row, _ key: String) -> String { row[key] as? String ?? "" }
    static func json(_ value: Any) throws -> String { String(decoding: try JSONSerialization.data(withJSONObject: value, options: [.sortedKeys, .fragmentsAllowed]), as: UTF8.self) }
    static func iso(_ millis: Double) -> String { let f = ISO8601DateFormatter(); f.formatOptions = [.withInternetDateTime, .withFractionalSeconds]; return f.string(from: Date(timeIntervalSince1970: millis / 1000)) }
    static func hash(_ value: String) -> String { SHA256.hash(data: Data(value.utf8)).map { String(format: "%02x", $0) }.joined() }
    static func canonicalNumber(_ value:Double)->String { FrontendPerformanceMath.canonicalNumber(value) }
    func redis(_ app: Application, _ suffix: String, _ command: String, _ args: [String] = []) async throws -> RESPValue { try await app.redis.send(command: command, with: ([RedisKeys.frontendPerformance(suffix)] + args).map { RESPValue(from: $0) }).get() }
    func eval(_ app: Application, _ script: String, _ keys: [String], _ args: [String] = []) async throws -> RESPValue { try await app.redis.send(command: "EVAL", with: ([script, String(keys.count)] + keys.map { RedisKeys.frontendPerformance($0) } + args).map { RESPValue(from: $0) }).get() }
    func execute(_ app: Application, _ sql: String, _ params: [String: String] = [:], body: String? = nil) async throws -> String {
        guard let raw = Env.shared.clickhouseUrl, var url = URLComponents(string: raw) else { throw Abort(.serviceUnavailable, reason: "ClickHouse 未配置") }
        url.queryItems = [URLQueryItem(name: "database", value: Env.shared.clickhouseDatabase), URLQueryItem(name: "date_time_input_format", value: "best_effort"), URLQueryItem(name: "output_format_json_quote_64bit_integers", value: "0"), URLQueryItem(name: "max_execution_time", value: "8")]
        url.queryItems! += params.map { URLQueryItem(name: "param_" + $0.key, value: $0.value) }
        if body != nil { url.queryItems!.append(URLQueryItem(name: "query", value: sql)) }
        let response = try await app.client.post(URI(string: url.string!)) { request in
            request.timeout = .seconds(8)
            request.headers.add(name: "X-ClickHouse-User", value: Env.shared.clickhouseUser)
            request.headers.add(name: "X-ClickHouse-Key", value: Env.shared.clickhousePassword)
            request.body = ByteBuffer(string: body ?? sql)
        }
        let text = response.body.map { String(decoding: Data(buffer: $0), as: UTF8.self) } ?? ""
        guard (200..<300).contains(Int(response.status.code)) else { app.logger.error("前端性能 ClickHouse 失败: \(text)"); throw Abort(.serviceUnavailable, reason: "性能存储暂不可用") }
        return text
    }
    func query(_ app: Application, _ sql: String, _ params: [String: String] = [:]) async throws -> [Row] {
        let body = try await execute(app, sql + " FORMAT JSONEachRow", params)
        return try body.split(separator: "\n").map { line in guard let row = try JSONSerialization.jsonObject(with: Data(line.utf8)) as? Row else { throw Abort(.internalServerError) }; return row }
    }
    func insert(_ app: Application, _ table: String, _ rows: [Row]) async throws {
        guard !rows.isEmpty else { return }
        _ = try await execute(app, "INSERT INTO \(table) FORMAT JSONEachRow", body: rows.map { try Self.json($0) }.joined(separator: "\n"))
    }
    func config(_ app: Application, fresh: Bool = false) async throws -> Row {
        if !fresh, let c = cached, Date().timeIntervalSince(cacheAt) < 10 { return c }
        let row = try await app.sql.raw("SELECT CAST(`config` AS CHAR) AS `config_json` FROM `mon_frontend_config` WHERE `id`=1").first()
        let value: Row
        if let row { let text = try row.decode(column: "config_json", as: String.self); guard let decoded = try JSONSerialization.jsonObject(with: Data(text.utf8)) as? Row else { throw Abort(.internalServerError) }; value = try FrontendPerformanceRules.config(decoded) }
        else { value = FrontendPerformanceRules.defaultConfig() }
        cached = value; cacheAt = Date(); return value
    }
    func saveConfig(_ app: Application, _ input: Row) async throws -> Row {
        let value = try FrontendPerformanceRules.config(input), serialized = try Self.json(value)
        // Atomic singleton upsert; controls are reliable state, not CH diagnostics.
        try await app.sql.raw("INSERT INTO `mon_frontend_config` (`id`,`config`,`create_time`,`update_time`) VALUES (1,\(bind: serialized),UTC_TIMESTAMP(),UTC_TIMESTAMP()) ON DUPLICATE KEY UPDATE `config`=VALUES(`config`),`update_time`=UTC_TIMESTAMP()").run()
        cached = value; cacheAt = Date(); return value
    }
    func ingest(_ app: Application, _ input: Row, origin: String, own: String) async throws -> Row {
        let batch = try FrontendPerformanceRules.batch(input), c = try await config(app)
        guard FrontendPerformanceRules.originAllowed(c, project: Self.s(batch, "project"), supplied: origin, own: own) else { throw Abort(.forbidden, reason: "来源未开启采集") }
        let events = batch["events"] as! [Row]
        let rows = try events.map { e -> Row in
            ["occurred_at": Self.iso(Self.n(e,"occurredAt")), "updated_at": e["updatedAt"]!, "id": e["id"]!, "project": batch["project"]!, "app": batch["app"]!, "environment": batch["environment"]!, "release": batch["release"]!, "session_id": batch["sessionId"]!, "metric": e["metric"]!, "value": e["value"]!, "sample_class": e["sampleClass"]!, "sample_rate": e["sampleRate"]!, "route": e["route"]!, "action": e["action"]!, "device": e["device"]!, "browser": e["browser"]!, "page_size": e["pageSize"]!, "status": e["status"]!, "request_id": e["requestId"]!, "trace_id": e["traceId"]!, "payload": try Self.json(e)]
        }
        try await insert(app, "mon_frontend_event", rows)
        let hours = Set(events.map { String(Int64(floor(Self.n($0,"occurredAt") / 3600000)) * 3600) })
        _ = try await eval(app, "local t=redis.call('TIME'); local now=tonumber(t[1])*1000+math.floor(tonumber(t[2])/1000); local revision=math.max(now,tonumber(redis.call('GET',KEYS[2]) or '0')+1); redis.call('SET',KEYS[2],revision); for i=1,#ARGV do redis.call('ZADD',KEYS[1],revision,ARGV[i]) end; return revision", ["dirty", "revision"], Array(hours))
        return ["accepted": rows.count]
    }
    static func filters(_ q: [String:String], _ params: inout [String:String]) -> String {
        var terms: [String] = []
        for key in ["project","app","environment","route","action","metric","release","device","browser"] { if let value = q[key], !value.isEmpty { params[key] = value; terms.append("`\(key)`={\(key):String}") } }
        if let size = q["pageSize"] { params["pageSize"] = size; terms.append("page_size={pageSize:UInt16}") }
        return terms.isEmpty ? "1" : terms.joined(separator: " AND ")
    }
    func events(_ app: Application, _ q: [String:String]) async throws -> Row {
        let hours = Int(q["hours"]!)!, limit = Int(q["limit"]!)!, page = Int(q["page"]!)!, sort = q["sort"] ?? "occurredAt"
        guard hours <= 720, ["occurredAt","value"].contains(sort) else { throw Abort(.badRequest, reason: "明细范围或排序无效") }
        let now = Date().timeIntervalSince1970 * 1000
        var p = ["start":Self.iso(now-Double(hours)*3600000),"end":Self.iso(now),"limit":String(limit),"offset":String((page-1)*limit)]
        var whereSQL = Self.filters(q, &p) + " AND occurred_at>=parseDateTime64BestEffort({start:String}) AND occurred_at<=parseDateTime64BestEffort({end:String})"
        if let value = q["sampleClass"] { p["sampleClass"] = value; whereSQL += " AND sample_class={sampleClass:String}" }
        let order = q["order"] == "asc" ? "ASC" : "DESC", field = sort == "value" ? "value" : "occurred_at"
        let rows = try await query(app,"SELECT payload,project,app,environment,release,session_id AS sessionId FROM mon_frontend_event FINAL WHERE \(whereSQL) ORDER BY \(field) \(order),occurred_at \(order),id \(order),project,app,environment LIMIT {limit:UInt32} OFFSET {offset:UInt32}",p)
        let count = try await query(app,"SELECT count() AS total FROM mon_frontend_event FINAL WHERE \(whereSQL)",p)
        return ["total":Self.n(count.first ?? [:],"total"),"rows":try rows.map { row -> Row in var event = try JSONSerialization.jsonObject(with: Data(Self.s(row,"payload").utf8)) as! Row; for key in ["project","app","environment","release","sessionId"] { event[key] = row[key] }; return event }]
    }
    static func quantileSQL(_ f: Double) -> String { let bucket = "histogram.1[indexOf(arrayCumSum(histogram.2),arrayFirst(x -> x >= ceil(count*\(f)),arrayCumSum(histogram.2)))]"; return "least(max,if(\(bucket)=0,0,(pow(1.01,\(bucket))-1)/if(metric='CLS',1000,1)))" }
    static var percentiles: String { "\(quantileSQL(0.5)) AS p50,\(quantileSQL(0.75)) AS p75,\(quantileSQL(0.95)) AS p95" }
    static func aggregate(_ source: String, _ group: String) -> String { "SELECT \(group),sum(n) AS count,sum(failures) AS errorCount,max(maximum) AS max,sumMap(buckets,counts) AS histogram FROM (\(source)) GROUP BY \(group)" }
    static func numeric(_ input: Row) -> Row {
        var row = input
        for key in ["count","errorCount","poorCount","pageSize"] { if row[key] != nil { row[key] = n(row,key) } }
        if let size = row.removeValue(forKey:"page_size") { row["pageSize"] = size }
        if let hour = row.removeValue(forKey:"hourLabel") { row["hour"] = hour }
        if s(row,"metric") == "http" { row["errorRate"] = n(row,"errorCount") / n(row,"count") } else { row["errorRate"] = NSNull(); row["errorCount"] = NSNull() }
        return row
    }
    func summary(_ app: Application, _ q: [String:String]) async throws -> Row {
        let sort = q["sort"] ?? "p95"
        guard ["p75","p95","count","max","poorCount","errorCount","errorRate","pageSize"].contains(sort) else { throw Abort(.badRequest, reason:"汇总排序无效") }
        let c = try await config(app), now = Int64(Date().timeIntervalSince1970 / 3600) * 3600
        var p = ["startHour":String(now-Int64(q["hours"]!)!*3600),"endHour":String(now),"limit":q["limit"]!,"offset":String((Int(q["page"]!)!-1)*Int(q["limit"]!)!)]
        let filter = Self.filters(q,&p), fields = Self.dimensions.map { "h.`\($0)` AS `\($0)`" }.joined(separator:",")
        let source = "SELECT h.hour AS hour,\(fields),h.count AS n,h.error_count AS failures,h.maximum AS maximum,h.buckets AS buckets,h.counts AS counts FROM mon_frontend_hourly AS h FINAL INNER JOIN (SELECT hour,revision FROM mon_frontend_hour_commit FINAL WHERE hour>=toDateTime({startHour:UInt32},'UTC') AND hour<=toDateTime({endHour:UInt32},'UTC')) AS c ON h.hour=c.hour AND h.revision=c.revision WHERE h.hour>=toDateTime({startHour:UInt32},'UTC') AND h.hour<=toDateTime({endHour:UInt32},'UTC') AND \(filter)"
        let grouped = Self.aggregate(source,Self.dims), thresholds = (c["alerts"] as! Row)["thresholds"] as! Row
        var cases:[String] = []; for (index,metric) in thresholds.keys.sorted().enumerated() { p["t\(index)"] = String(Self.n(thresholds,metric)); cases.append("metric='\(metric)',{t\(index):Float64}") }
        let threshold = cases.isEmpty ? "1e100" : "multiIf(\(cases.joined(separator:",")),1e100)"
        let poor = "arraySum(arrayMap((bucket,n) -> if(least(max,if(bucket=0,0,(pow(1.01,bucket)-1)/if(metric='CLS',1000,1)))>\(threshold),n,0),histogram.1,histogram.2)) AS poorCount"
        let field = sort == "pageSize" ? "page_size" : sort, order = q["order"] == "asc" ? "ASC" : "DESC"
        let rows = try await query(app,"SELECT \(Self.dims),count,errorCount,if(metric='http',errorCount/count,NULL) AS errorRate,max,\(Self.percentiles),\(poor) FROM (\(grouped)) ORDER BY \(field) \(order),\(Self.dims) LIMIT {limit:UInt32} OFFSET {offset:UInt32}",p)
        let total = try await query(app,"SELECT count() AS total FROM (\(grouped))",p)
        let trend = try await query(app,"SELECT project,app,environment,page_size,formatDateTime(hour,'%Y-%m-%dT%H:%i:%SZ','UTC') AS hourLabel,metric,count,errorCount,\(Self.percentiles) FROM (\(Self.aggregate(source,"project,app,environment,page_size,hour,metric"))) ORDER BY hour,project,app,environment,metric,page_size LIMIT 60001",p)
        let releases = try await query(app,"SELECT project,app,environment,page_size,release,metric,count,errorCount,\(Self.percentiles) FROM (\(Self.aggregate(source,"project,app,environment,page_size,release,metric"))) ORDER BY count DESC,project,app,environment,release,metric,page_size LIMIT 201",p)
        let pending = try await redis(app,"dirty","ZCARD").int ?? 0
        let errors = try await redis(app,"rollup_errors","HGETALL").array ?? []
        var failures:[Row] = []; for i in stride(from:0,to:errors.count-1,by:2) { if let h = Double(errors[i].string ?? "") { failures.append(["hour":Self.iso(h*1000),"error":errors[i+1].string ?? ""]) } }
        return ["rows":rows.map(Self.numeric),"total":Self.n(total.first ?? [:],"total"),"trend":Array(trend.prefix(60000)).map(Self.numeric),"releases":Array(releases.prefix(200)).map(Self.numeric),"alerts":try await alertWindows(app,c,q).filter { Self.s($0,"state") == "breach" },"capabilities":["rawRetentionDays":30,"hourlyRetentionDays":180,"rawMaxHours":720,"histogramRelativeError":0.01,"histogramResolutionMs":0.01,"clsResolution":0.00001,"source":"hourly_baseline","aggregationIntervalSeconds":10,"aggregationLagSeconds":NSNull(),"pendingHours":pending,"trendTruncated":trend.count>60000,"releaseTruncated":releases.count>200,"rollupErrors":failures,"timeRange":"utc_hour_buckets"]]
    }
}
