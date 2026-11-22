import Foundation
import Redis
import SQLKit
import Vapor

extension FrontendPerformanceService {
    func maintain(_ app: Application) async throws {
        // Actor methods re-enter at await; prevent this process from queueing overlapping ticks.
        let token = UUID().uuidString
        guard try await redis(app,"lease","SET",[token,"EX","60","NX"]).string == "OK" else { return }
        do {
            try await pruneCoordination(app)
            do { try await rebuild(app) } catch { app.logger.report(error:error) }
            if try await redis(app,"lease","GET").string == token { try await publishAlerts(app,token) }
            if try await redis(app,"lease","GET").string == token { try await cleanup(app) }
        } catch {
            _ = try? await eval(app,"if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('DEL',KEYS[1]) end return 0",["lease"],[token]); throw error
        }
        _ = try await eval(app,"if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('DEL',KEYS[1]) end return 0",["lease"],[token])
    }
    func pruneCoordination(_ app:Application) async throws {
        let now=Date().timeIntervalSince1970
        for suffix in ["rollup_errors","alert_states"] {
            let values=try await redis(app,suffix,"HGETALL").array ?? []
            var pairs:[(String,Double)]=[]
            for i in stride(from:0,to:max(0,values.count-1),by:2) {
                guard let key=values[i].string else{continue}
                let at=suffix=="rollup_errors" ? Double(key) ?? 0 : Double(values[i+1].string?.split(separator:":").last.map(String.init) ?? "") ?? 0
                pairs.append((key,at))
            }
            pairs.sort{$0.1<$1.1};let extra=max(0,pairs.count-9000)
            let expired=pairs.enumerated().filter{$0.offset<extra || $0.element.1<now-31*86400}.map{$0.element.0}
            if !expired.isEmpty{_ = try await redis(app,suffix,"HDEL",expired)}
        }
    }
    func rebuild(_ app: Application) async throws {
        let pending = try await redis(app,"dirty","ZRANGE",["0","1023","WITHSCORES"]).array ?? [], now = Int64(Date().timeIntervalSince1970)
        var selected:(String,String)?
        for index in stride(from:0,to:max(0,pending.count-1),by:2) {
            guard let hour = pending[index].string, let revision = pending[index+1].string else { continue }
            let retry = try await redis(app,"retry","ZSCORE",[hour]).string.flatMap(Double.init) ?? 0
            if retry <= Double(now) { selected=(hour,revision); break }
        }
        guard let (hour,revision)=selected, let h=Int64(hour), h % 3600 == 0 else { return }
        if h < now-30*86400 {
            _ = try await redis(app,"rollup_errors","HSET",[hour,"明细已超过30天,无法重建"])
            _ = try await redis(app,"rollup_errors","EXPIRE",[String(31*86400)])
            _ = try await redis(app,"dirty","ZREM",[hour]); _ = try await redis(app,"retry","ZREM",[hour]); return
        }
        do {
            try await rebuildHour(app,h,revision)
            _ = try await redis(app,"retry","ZREM",[hour]); _ = try await redis(app,"rollup_errors","HDEL",[hour])
        } catch {
            _ = try await redis(app,"retry","ZADD",[String(now+60),hour]); _ = try await redis(app,"rollup_errors","HSET",[hour,String(String(describing:error).prefix(256))]); _ = try await redis(app,"rollup_errors","EXPIRE",[String(31*86400)]); throw error
        }
    }
    func rebuildHour(_ app: Application,_ hour:Int64,_ revision:String) async throws {
        let rows = try await query(app,"SELECT \(Self.dims),\(Self.bucket) AS bucket,count() AS n,countIf(metric='http' AND (status=0 OR status>=400 OR JSONExtractString(payload,'attribution','phase')='error')) AS failures,max(value) AS maximum FROM mon_frontend_event FINAL WHERE occurred_at>=toDateTime({hour:UInt32},'UTC') AND occurred_at<toDateTime({end:UInt32},'UTC') AND sample_class='baseline' GROUP BY \(Self.dims),bucket LIMIT 100001",["hour":String(hour),"end":String(hour+3600)])
        guard rows.count <= 100000 else { throw Abort(.serviceUnavailable,reason:"小时分桶超过上限") }
        var groups:[String:Row]=[:]
        for row in rows {
            let id = try Self.json(Self.dimensions.map { row[$0] ?? NSNull() })
            var group = groups[id] ?? ["hour":Self.iso(Double(hour)*1000),"revision":UInt64(revision)!,"count":0.0,"error_count":0.0,"maximum":0.0,"buckets":[Double](),"counts":[Double]()]
            for key in Self.dimensions { group[key]=row[key] }
            group["count"]=Self.n(group,"count")+Self.n(row,"n"); group["error_count"]=Self.n(group,"error_count")+Self.n(row,"failures");group["maximum"]=max(Self.n(group,"maximum"),Self.n(row,"maximum"))
            group["buckets"]=(group["buckets"] as! [Double])+[Self.n(row,"bucket")];group["counts"]=(group["counts"] as! [Double])+[Self.n(row,"n")];groups[id]=group
        }
        let snapshots=Array(groups.values)
        guard snapshots.count<=10000, try JSONSerialization.data(withJSONObject:snapshots).count<=16*1024*1024 else { throw Abort(.serviceUnavailable,reason:"小时快照超过上限") }
        try await insert(app,"mon_frontend_hourly",snapshots)
        try await insert(app,"mon_frontend_hour_commit",[["hour":Self.iso(Double(hour)*1000),"revision":UInt64(revision)!]])
        _ = try await eval(app,"local current=redis.call('ZSCORE',KEYS[1],ARGV[1]); if current and tonumber(current)<=tonumber(ARGV[2]) then return redis.call('ZREM',KEYS[1],ARGV[1]) end return 0",["dirty"],[String(hour),revision])
    }
    static func quantile(_ bins:[(Double,Double)],_ fraction:Double,_ maximum:Double,_ metric:String)->Double {
        FrontendPerformanceMath.quantile(bins,fraction,maximum,metric)
    }
    static func alertIdentity(_ row:Row)->String { (["project","app","environment","route","action","metric"].map{s(row,$0)}+[String(Int(n(row,"pageSize")))]).joined(separator:"\0") }
    func alertWindows(_ app:Application,_ c:Row,_ q:[String:String]?=nil) async throws->[Row] {
        let settings=c["alerts"] as! Row
        guard c["enabled"] as? Bool == true, settings["enabled"] as? Bool == true else{return []}
        let width=Int64(Self.n(settings,"windowMinutes"))*60, windows=Int(Self.n(settings,"consecutiveWindows")), minimum=Self.n(settings,"minSamples"), end=Int64(Date().timeIntervalSince1970)/width*width
        var p=["window":String(width),"end":String(end),"start":String(end-width*Int64(windows))]
        let filter=q.map{Self.filters($0,&p)} ?? "environment='production'"
        let rows=try await query(app,"SELECT project,app,environment,route,action,metric,page_size AS pageSize,intDiv(toUnixTimestamp(occurred_at),{window:UInt32})*{window:UInt32} AS window,\(Self.bucket) AS bucket,count() AS n,max(value) AS maximum FROM mon_frontend_event FINAL WHERE sample_class='baseline' AND occurred_at>=toDateTime({start:UInt32},'UTC') AND occurred_at<toDateTime({end:UInt32},'UTC') AND \(filter) GROUP BY project,app,environment,route,action,metric,page_size,window,bucket LIMIT 100001",p)
        guard rows.count<=100000 else{throw Abort(.serviceUnavailable,reason:"告警维度超过上限")}
        let thresholds=settings["thresholds"] as! Row, projects=c["projects"] as! [Row]
        var groups:[String:(Row,[Int64:([(Double,Double)],Double)])]=[:]
        for row in rows {
            let metric=Self.s(row,"metric")
            guard thresholds[metric] != nil, projects.contains(where:{Self.s($0,"id")==Self.s(row,"project") && $0["enabled"] as? Bool == true}) else{continue}
            let id=Self.alertIdentity(row);var group=groups[id] ?? (row,[:]);var window=group.1[Int64(Self.n(row,"window"))] ?? ([],0)
            window.0.append((Self.n(row,"bucket"),Self.n(row,"n")));window.1=max(window.1,Self.n(row,"maximum"));group.1[Int64(Self.n(row,"window"))]=window;groups[id]=group
        }
        var out:[Row]=[]
        for (_,group) in groups {
            guard group.1.count==windows, group.1.values.allSatisfy({$0.0.reduce(0){$0+$1.1}>=minimum}) else{continue}
            let threshold=Self.n(thresholds,Self.s(group.0,"metric")), values=group.1.values.map{Self.quantile($0.0,0.75,$0.1,Self.s(group.0,"metric"))}
            let state:String
            if values.allSatisfy({$0>threshold}) {state="breach"}else if values.allSatisfy({$0<=threshold}){state="healthy"}else{continue}
            var row=group.0;for key in ["bucket","window","n","maximum"]{row.removeValue(forKey:key)}
            row["threshold"]=threshold;row["state"]=state;row["count"]=group.1.values.reduce(0){$0+$1.0.reduce(0){$0+$1.1}};row["p75"]=values.max()!;row["windows"]=windows;row["windowEnd"]=Self.iso(Double(end)*1000);out.append(row)
        }
        return out.sorted{Self.alertIdentity($0)<Self.alertIdentity($1)}
    }
    func publishAlerts(_ app:Application,_ token:String) async throws {
        let c=try await config(app), settings=c["alerts"] as! Row
        guard c["enabled"] as? Bool == true,settings["enabled"] as? Bool == true else{return}
        let signature=FrontendPerformanceMath.signature(c)
        let stateRound=Self.hash(signature)+":"+String(Int(Date().timeIntervalSince1970)/(Int(Self.n(settings,"windowMinutes"))*60)), revision=try await redis(app,"revision","GET").string ?? "0", round=stateRound+":"+revision
        if try await redis(app,"alert_round","GET").string==round{return}
        for row in try await alertWindows(app,c) {
            guard try await eval(app,"if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('EXPIRE',KEYS[1],60) end return 0",["lease"],[token]).int != 0 else{return}
            let id=String(Self.hash(Self.alertIdentity(row)).prefix(32)),state=Self.s(row,"state"),prefix=stateRound+":"+state+":"
            if try await redis(app,"alert_states","HGET",[id]).string?.hasPrefix(prefix)==true{continue}
            let exists=try await app.sql.select().column("id").from("mon_frontend_alert").where("id",.equal,id).first() != nil
            if exists || state=="breach" { let payload=try Self.json(row);try await app.sql.raw("INSERT INTO `mon_frontend_alert` (`id`,`state`,`payload`,`updated_at`) VALUES (\(bind:id),\(bind:state),\(bind:payload),UTC_TIMESTAMP()) ON DUPLICATE KEY UPDATE `state`=VALUES(`state`),`payload`=VALUES(`payload`),`updated_at`=VALUES(`updated_at`)").run() }
            _ = try await redis(app,"alert_states","HSET",[id,prefix+String(Int(Date().timeIntervalSince1970))]);_ = try await redis(app,"alert_states","EXPIRE",[String(31*86400)])
        }
        _ = try await eval(app,"if redis.call('GET',KEYS[1])==ARGV[1] then redis.call('SET',KEYS[2],ARGV[2],'EX',86400);return 1 end return 0",["lease","alert_round"],[token,round])
        try await app.sql.raw("DELETE FROM `mon_frontend_alert` WHERE `state`='healthy' AND `updated_at`<UTC_TIMESTAMP()-INTERVAL 30 DAY LIMIT 1000").run()
    }
    func cleanup(_ app:Application) async throws {
        let round=String(Int(Date().timeIntervalSince1970)/3600)
        if try await redis(app,"cleanup_round","GET").string==round{return}
        _ = try await redis(app,"cleanup_round","SET",[round,"EX","7200"])
        let rows=try await query(app,"SELECT toUnixTimestamp(h.hour) AS bucketHour,c.revision AS committedRevision FROM mon_frontend_hourly AS h INNER JOIN (SELECT hour,revision FROM mon_frontend_hour_commit FINAL) AS c ON h.hour=c.hour WHERE h.revision<c.revision AND h.hour<toStartOfHour(now()) AND h.hour>=now()-INTERVAL 30 DAY GROUP BY h.hour,c.revision ORDER BY h.hour DESC LIMIT 24")
        var clauses:[String]=[],p:[String:String]=[:]
        for (i,row) in rows.enumerated(){p["h\(i)"]=String(Int64(Self.n(row,"bucketHour")));p["r\(i)"]=String(UInt64(Self.n(row,"committedRevision")));clauses.append("(hour=toDateTime({h\(i):UInt32},'UTC') AND revision<{r\(i):UInt64})")}
        if !clauses.isEmpty{_ = try await execute(app,"DELETE FROM mon_frontend_hourly WHERE \(clauses.joined(separator:" OR ")) SETTINGS lightweight_deletes_sync=0",p)}
    }
    func alertHistory(_ app:Application,_ q:[String:String]) async throws->Row {
        var conditions:SQLQueryString=" WHERE 1=1"
        for key in ["project","app","environment","route","action","metric","pageSize"] {if let value=q[key]{conditions += SQLQueryString(stringLiteral:" AND JSON_UNQUOTE(JSON_EXTRACT(`payload`,'$.\(key)'))=");conditions += "\(bind:value)"}}
        if let state=q["state"]{conditions += " AND `state`=\(bind:state)"}
        var count:SQLQueryString="SELECT COUNT(*) AS total FROM `mon_frontend_alert`";count += conditions
        let total=try await app.sql.raw(count).first()?.decode(column:"total",as:Int.self) ?? 0
        var sql:SQLQueryString="SELECT `id`,CAST(`payload` AS CHAR) AS `payload_json`,DATE_FORMAT(`updated_at`,'%Y-%m-%dT%H:%i:%s.000Z') AS `updatedAt` FROM `mon_frontend_alert`";sql += conditions
        let limit=Int(q["limit"]!)!,offset=(Int(q["page"]!)!-1)*limit
        sql += " ORDER BY `updated_at` DESC,`id` ASC LIMIT \(bind:limit) OFFSET \(bind:offset)"
        let rows=try await app.sql.raw(sql).all();return ["total":total,"rows":try rows.map{row->Row in let text=try row.decode(column:"payload_json",as:String.self);var value=try JSONSerialization.jsonObject(with:Data(text.utf8))as! Row;value["id"]=try row.decode(column:"id",as:String.self);value["updatedAt"]=try row.decode(column:"updatedAt",as:String.self);return value}]
    }
}
