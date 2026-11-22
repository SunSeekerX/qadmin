using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using global::System.Text.Json.Nodes;
using SqlSugar;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Config;
using QAdmin.Entities;
using QAdmin.Infrastructure.ClickHouse;
using QAdmin.Infrastructure.Redis;
using static QAdmin.Modules.Monitor.FrontendRules;

namespace QAdmin.Modules.Monitor;

[SugarTable("mon_frontend_config")]
public sealed class FrontendConfigEntity : BaseEntity
{
    [SugarColumn(ColumnName="id",IsPrimaryKey=true)] public byte Id {get;set;}=1;
    [SugarColumn(ColumnName="config")] public string Config {get;set;}="";
}
[SugarTable("mon_frontend_alert")]
public sealed class FrontendAlertEntity
{
    [SugarColumn(ColumnName="id",IsPrimaryKey=true)] public string Id {get;set;}="";
    [SugarColumn(ColumnName="state")] public string State {get;set;}="";
    [SugarColumn(ColumnName="payload")] public string Payload {get;set;}="";
    [SugarColumn(ColumnName="updated_at")] public DateTime UpdatedAt {get;set;}
}

// Native C# collector: shared SQL/Redis/storage contracts, no delegation to another runtime.
public sealed class FrontendObservabilityService : BackgroundService
{
    private readonly ISqlSugarClient db;
    private readonly IDatabase redis;
    private readonly ClickHouseClient ch;
    private readonly AppConfig appConfig;
    private readonly ILogger<FrontendObservabilityService> log;
    private static readonly string[] Dimensions=["project","app","environment","release","route","action","metric","device","browser","page_size"];
    private static readonly string Dims=string.Join(',',Dimensions.Select(x=>"`"+x+"`"));
    private const string Raw="mon_frontend_event",Hourly="mon_frontend_hourly",Commits="mon_frontend_hour_commit";
    private const string Bucket="if(value=0,0,1+toUInt32(floor(log(1+value*if(metric='CLS',1000,1))/log(1.01))))";
    private const string DirtyLua="local t=redis.call('TIME'); local now=tonumber(t[1])*1000+math.floor(tonumber(t[2])/1000); local revision=math.max(now,tonumber(redis.call('GET',KEYS[2]) or '0')+1); redis.call('SET',KEYS[2],revision); for i=1,#ARGV do redis.call('ZADD',KEYS[1],revision,ARGV[i]) end; return revision";
    private const string ReleaseLua="if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('DEL',KEYS[1]) end return 0";
    private const string CleanLua="local current=redis.call('ZSCORE',KEYS[1],ARGV[1]); if current and tonumber(current)<=tonumber(ARGV[2]) then return redis.call('ZREM',KEYS[1],ARGV[1]) end return 0";
    private static long Now=>DateTimeOffset.UtcNow.ToUnixTimeSeconds();
    private static string Stamp(double ms)=>DateTimeOffset.FromUnixTimeMilliseconds((long)ms).UtcDateTime.ToString("yyyy-MM-dd HH:mm:ss.fff",CultureInfo.InvariantCulture);
    private static string Hash(string value)=>Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(value))).ToLowerInvariant();
    public FrontendObservabilityService(ISqlSugarClient db,IConnectionMultiplexer mux,ClickHouseClient ch,AppConfig cfg,ILogger<FrontendObservabilityService> log)
    {this.db=db;redis=mux.GetDatabase();this.ch=ch;appConfig=cfg;this.log=log;}
    private async Task InsertAsync(string table,IReadOnlyList<IReadOnlyDictionary<string,object?>> rows){using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(8));await ch.InsertAsync(table,rows,timeout.Token);}
    private async Task CommandAsync(string sql){using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(8));await ch.CommandAsync(sql,timeout.Token);}
    public async Task<JsonObject> GetConfigAsync()
    {var row=await db.Queryable<FrontendConfigEntity>().Where(x=>x.Id==1).FirstAsync();return row==null?DefaultConfig():ValidateConfig(JsonNode.Parse(row.Config)!.AsObject());}
    public async Task<JsonObject> SaveConfigAsync(JsonObject input)
    {var config=ValidateConfig(input);await db.Storageable(new FrontendConfigEntity{Config=config.ToJsonString(Json),CreateTime=DateTime.UtcNow,UpdateTime=DateTime.UtcNow}).ExecuteCommandAsync();return config;}
    public async Task<JsonObject> IngestAsync(JsonObject input,string origin,string own,string ip)
    {
        var rate=(long)await redis.ScriptEvaluateAsync("local n=redis.call('INCR',KEYS[1]);if n==1 then redis.call('EXPIRE',KEYS[1],60) end;return n",[RedisKeys.FrontendRate(ip)],[]);if(rate>120)throw new ApiException("性能上报过于频繁",429);
        var batch=Batch(input);if(!OriginAllowed(await GetConfigAsync(),S(batch["project"]),origin,own))throw new ApiException("此项目或来源未开启前端性能采集",403);
        var rows=new List<IReadOnlyDictionary<string,object?>>();var hours=new HashSet<long>();
        foreach(var e in batch["events"]!.AsArray().OfType<JsonObject>())
        {var row=new Dictionary<string,object?>();foreach(var f in new[]{"project","app","environment","release"})row[f]=S(batch[f]);row["session_id"]=S(batch["sessionId"]);foreach(var f in new[]{"id","metric","route","action","device","browser"})row[f]=S(e[f]);row["occurred_at"]=Stamp(N(e["occurredAt"]));row["updated_at"]=(long)N(e["updatedAt"]);row["value"]=N(e["value"]);row["sample_class"]=S(e["sampleClass"]);row["sample_rate"]=N(e["sampleRate"]);row["page_size"]=(int)N(e["pageSize"]);row["status"]=(int)N(e["status"]);row["request_id"]=S(e["requestId"]);row["trace_id"]=S(e["traceId"]);row["payload"]=e.ToJsonString(Json);rows.Add(row);hours.Add((long)N(e["occurredAt"])/3600000*3600);}
        await InsertAsync(Raw,rows);await redis.ScriptEvaluateAsync(DirtyLua,[RedisKeys.FrontendDirty,RedisKeys.FrontendRevision],hours.Select(x=>(RedisValue)x).ToArray());return new JsonObject{["accepted"]=rows.Count};
    }
    private static string Filters(Dictionary<string,string> q,Dictionary<string,object?> p)
    {var clauses=new List<string>();foreach(var f in new[]{"project","app","environment","route","action","metric","release","device","browser"})if(q.TryGetValue(f,out var v)&&v!=""){p[f]=v;clauses.Add("`"+f+"`={"+f+":String}");}if(q.TryGetValue("pageSize",out var size)){p["pageSize"]=size;clauses.Add("page_size={pageSize:UInt16}");}return clauses.Count==0?"1":string.Join(" AND ",clauses);}
    private static string Quantile(double p)
    {var bucket=$"histogram.1[indexOf(arrayCumSum(histogram.2),arrayFirst(x -> x >= ceil(count*{p.ToString(CultureInfo.InvariantCulture)}),arrayCumSum(histogram.2)))]";return $"least(max,if({bucket}=0,0,(pow(1.01,{bucket})-1)/if(metric='CLS',1000,1)))";}
    private static string Percentiles=>Quantile(.5)+" AS p50,"+Quantile(.75)+" AS p75,"+Quantile(.95)+" AS p95";
    private static string Aggregate(string source,string group)=>$"SELECT {group},sum(n) AS count,sum(failures) AS errorCount,max(maximum) AS max,sumMap(buckets,counts) AS histogram FROM ({source}) GROUP BY {group}";
    private static void Normalize(JsonObject row)
    {foreach(var f in new[]{"count","p50","p75","p95","max","poorCount","pageSize"})if(row[f]!=null)row[f]=N(row[f]);if(S(row["metric"])=="http"){row["errorCount"]=N(row["errorCount"]);row["errorRate"]=N(row["count"])==0?null:N(row["errorCount"])/N(row["count"]);}else{row["errorCount"]=null;row["errorRate"]=null;}row.Remove("page_size");}
    public async Task<JsonObject> EventsAsync(Dictionary<string,string> q)
    {
        Require(int.Parse(q["hours"])<=720,"raw retention 30 days");var sort=q.GetValueOrDefault("sort","");Require(sort is "" or "value" or "occurredAt","sort");var p=new Dictionary<string,object?>{{"start",Stamp((Now-int.Parse(q["hours"])*3600)*1000)},{"end",Stamp(Now*1000)},{"limit",q["limit"]},{"offset",(int.Parse(q["page"])-1)*int.Parse(q["limit"])}};
        var where=Filters(q,p)+" AND occurred_at>=parseDateTime64BestEffort({start:String}) AND occurred_at<=parseDateTime64BestEffort({end:String})";if(q.TryGetValue("sampleClass",out var sample)&&sample!=""){where+=" AND sample_class={sampleClass:String}";p["sampleClass"]=sample;}
        var rows=await ch.QueryAsync($"SELECT payload,project,app,environment,release,session_id AS sessionId FROM {Raw} FINAL WHERE {where} ORDER BY {(sort=="value"?"value":"occurred_at")} {q["order"]},occurred_at {q["order"]},id {q["order"]},project,app,environment LIMIT {{limit:UInt32}} OFFSET {{offset:UInt32}}",p);
        var total=await ch.QueryAsync($"SELECT count() AS total FROM {Raw} FINAL WHERE {where}",p);
        var output=rows.Select(row=>{var value=JsonNode.Parse(S(row["payload"]))!.AsObject();foreach(var f in new[]{"project","app","environment","release","sessionId"})value[f]=row[f]?.DeepClone();return value;});return new JsonObject{["rows"]=JsonRows(output),["total"]=N(total[0]["total"])};
    }
    public async Task<JsonObject> SummaryAsync(Dictionary<string,string> q)
    {
        var sort=q.GetValueOrDefault("sort","p95");Require(new[]{"p75","p95","count","max","poorCount","errorCount","errorRate","pageSize"}.Contains(sort),"sort");var config=await GetConfigAsync();var p=new Dictionary<string,object?>{{"startHour",(Now-int.Parse(q["hours"])*3600)/3600*3600},{"endHour",Now/3600*3600},{"limit",q["limit"]},{"offset",(int.Parse(q["page"])-1)*int.Parse(q["limit"])}};
        var source=$"SELECT h.hour AS hour,{string.Join(',',Dimensions.Select(f=>"h.`"+f+"` AS `"+f+"`"))},h.count AS n,h.error_count AS failures,h.maximum AS maximum,h.buckets AS buckets,h.counts AS counts FROM {Hourly} AS h FINAL INNER JOIN (SELECT hour,revision FROM {Commits} FINAL WHERE hour>=toDateTime({{startHour:UInt32}},'UTC') AND hour<=toDateTime({{endHour:UInt32}},'UTC')) AS c ON h.hour=c.hour AND h.revision=c.revision WHERE h.hour>=toDateTime({{startHour:UInt32}},'UTC') AND h.hour<=toDateTime({{endHour:UInt32}},'UTC') AND {Filters(q,p)}";
        var cases=new List<string>();foreach(var pair in config["alerts"]!["thresholds"]!.AsObject()){var key="threshold"+cases.Count;p[key]=N(pair.Value);cases.Add($"metric='{pair.Key}',{{{key}:Float64}}");}var threshold=cases.Count>0?"multiIf("+string.Join(',',cases)+",1e100)":"1e100";
        var poor=$"arraySum(arrayMap((bucket,n) -> if(least(max,if(bucket=0,0,(pow(1.01,bucket)-1)/if(metric='CLS',1000,1)))>{threshold},n,0),histogram.1,histogram.2)) AS poorCount";var grouped=Aggregate(source,Dims);
        var rows=await ch.QueryAsync($"SELECT {Dims},page_size AS pageSize,count,errorCount,if(metric='http',errorCount/count,NULL) AS errorRate,max,{Percentiles},{poor} FROM ({grouped}) ORDER BY {sort} {q["order"]},{Dims} LIMIT {{limit:UInt32}} OFFSET {{offset:UInt32}}",p);
        var total=await ch.QueryAsync($"SELECT count() AS total FROM ({grouped})",p);
        var trend=await ch.QueryAsync($"SELECT project,app,environment,page_size AS pageSize,formatDateTime(hour,'%Y-%m-%dT%H:%i:%SZ','UTC') AS hourLabel,metric,count,errorCount,{Percentiles} FROM ({Aggregate(source,"project,app,environment,page_size,hour,metric")}) ORDER BY hour,project,app,environment,metric,page_size LIMIT 60001",p);
        var releases=await ch.QueryAsync($"SELECT project,app,environment,page_size AS pageSize,release,metric,count,errorCount,{Percentiles} FROM ({Aggregate(source,"project,app,environment,page_size,release,metric")}) ORDER BY count DESC,project,app,environment,release,metric,page_size LIMIT 201",p);
        foreach(var r in rows)Normalize(r);foreach(var r in trend){r["hour"]=r["hourLabel"]?.DeepClone();r.Remove("hourLabel");Normalize(r);}foreach(var r in releases)Normalize(r);
        var errors=await redis.HashGetAllAsync(RedisKeys.FrontendErrors);
        return new JsonObject{["rows"]=JsonRows(rows),["total"]=N(total[0]["total"]),["trend"]=JsonRows(trend.Take(60000)),["releases"]=JsonRows(releases.Take(200)),["alerts"]=JsonRows(await AlertsAsync(config,q)),["capabilities"]=new JsonObject{["rawRetentionDays"]=30,["hourlyRetentionDays"]=180,["rawMaxHours"]=720,["histogramRelativeError"]=.01,["histogramResolutionMs"]=.01,["clsResolution"]=.00001,["source"]="hourly_baseline",["aggregationIntervalSeconds"]=10,["aggregationLagSeconds"]=null,["pendingHours"]=await redis.SortedSetLengthAsync(RedisKeys.FrontendDirty),["trendTruncated"]=trend.Count>60000,["releaseTruncated"]=releases.Count>200,["rollupErrors"]=new JsonArray(errors.OrderByDescending(x=>(long)x.Name).Select(x=>(JsonNode)new JsonObject{["hour"]=DateTimeOffset.FromUnixTimeSeconds((long)x.Name).ToString("yyyy-MM-ddTHH:mm:ssZ"),["error"]=x.Value.ToString()}).ToArray()),["timeRange"]="utc_hour_buckets"}};
    }
    private sealed class Group
    {public JsonObject Labels=new();public long Count,Errors;public double Max;public List<(uint Bucket,long Count)> Bins=new();}
    private static string Identity(JsonObject row,IEnumerable<string> dimensions)=>string.Join('\0',dimensions.Select(f=>S(row[f])));
    private static double Quantile(Group group,double fraction,string metric)
    {var target=Math.Ceiling(group.Count*fraction);long sum=0;foreach(var bin in group.Bins.OrderBy(x=>x.Bucket)){sum+=bin.Count;if(sum>=target)return Math.Min(group.Max,bin.Bucket==0?0:(Math.Pow(1.01,bin.Bucket)-1)/(metric=="CLS"?1000:1));}return group.Max;}
    public async Task RebuildHourAsync()
    {
        var pending=await redis.SortedSetRangeByRankWithScoresAsync(RedisKeys.FrontendDirty,0,1023);var retries=(await redis.SortedSetRangeByRankWithScoresAsync(RedisKeys.FrontendRetry,0,1023)).ToDictionary(x=>x.Element.ToString(),x=>x.Score);
        var selected=pending.FirstOrDefault(x=>!retries.TryGetValue(x.Element.ToString(),out var retry)||retry<=Now);if(selected.Element.IsNull)return;var hour=(long)selected.Element;var revision=(long)selected.Score;
        if(hour<Now-30*86400){await redis.HashSetAsync(RedisKeys.FrontendErrors,hour,"原始数据已超过30天，聚合缺失不可重建");await redis.KeyExpireAsync(RedisKeys.FrontendErrors,TimeSpan.FromDays(31));await redis.SortedSetRemoveAsync(RedisKeys.FrontendDirty,hour);await redis.SortedSetRemoveAsync(RedisKeys.FrontendRetry,hour);return;}
        try
        {
            var rows=await ch.QueryAsync($"SELECT {Dims},{Bucket} AS bucket,count() AS n,countIf(metric='http' AND (status=0 OR status>=400 OR JSONExtractString(payload,'attribution','phase')='error')) AS failures,max(value) AS maximum FROM {Raw} FINAL WHERE occurred_at>=toDateTime({{hour:UInt32}},'UTC') AND occurred_at<toDateTime({{end:UInt32}},'UTC') AND sample_class='baseline' GROUP BY {Dims},bucket LIMIT 100001",new Dictionary<string,object?>{{"hour",hour},{"end",hour+3600}});
            if(rows.Count>100000)throw new InvalidOperationException("性能小时超过100000桶");var groups=new Dictionary<string,Group>();
            foreach(var row in rows){var key=Identity(row,Dimensions);if(!groups.TryGetValue(key,out var g)){if(groups.Count>=10000)throw new InvalidOperationException("性能小时超过10000组");g=new Group();foreach(var f in Dimensions)g.Labels[f]=row[f]?.DeepClone();groups[key]=g;}g.Count+=(long)N(row["n"]);g.Errors+=(long)N(row["failures"]);g.Max=Math.Max(g.Max,N(row["maximum"]));g.Bins.Add(((uint)N(row["bucket"]),(long)N(row["n"])));}
            var snapshots=new List<IReadOnlyDictionary<string,object?>>();foreach(var g in groups.Values){var row=new Dictionary<string,object?>{{"hour",DateTimeOffset.FromUnixTimeSeconds(hour).ToString("yyyy-MM-dd HH:mm:ss")},{"revision",revision},{"count",g.Count},{"error_count",g.Errors},{"maximum",g.Max},{"buckets",g.Bins.OrderBy(x=>x.Bucket).Select(x=>x.Bucket).ToArray()},{"counts",g.Bins.OrderBy(x=>x.Bucket).Select(x=>x.Count).ToArray()}};foreach(var f in Dimensions)row[f]=f=="page_size"?(object)(int)N(g.Labels[f]):S(g.Labels[f]);snapshots.Add(row);}
            if(Encoding.UTF8.GetByteCount(global::System.Text.Json.JsonSerializer.Serialize(snapshots,Json))>16*1024*1024)throw new InvalidOperationException("性能小时快照超过16MiB");
            await InsertAsync(Hourly,snapshots);await InsertAsync(Commits,[new Dictionary<string,object?>{{"hour",DateTimeOffset.FromUnixTimeSeconds(hour).ToString("yyyy-MM-dd HH:mm:ss")},{"revision",revision}}]);await redis.ScriptEvaluateAsync(CleanLua,[RedisKeys.FrontendDirty],[hour,revision]);await redis.SortedSetRemoveAsync(RedisKeys.FrontendRetry,hour);await redis.HashDeleteAsync(RedisKeys.FrontendErrors,hour);
        }catch(Exception e){await redis.SortedSetAddAsync(RedisKeys.FrontendRetry,hour,Now+60);await redis.HashSetAsync(RedisKeys.FrontendErrors,hour,e.Message[..Math.Min(256,e.Message.Length)]);await redis.KeyExpireAsync(RedisKeys.FrontendErrors,TimeSpan.FromDays(31));throw;}
    }
    public async Task<List<JsonObject>> AlertsAsync(JsonObject config,Dictionary<string,string>? query=null)
    {
        var output=new List<JsonObject>();var policy=config["alerts"]!;if(config["enabled"]!.GetValue<bool>()!=true||policy["enabled"]!.GetValue<bool>()!=true)return output;var width=(long)N(policy["windowMinutes"])*60;var end=Now/width*width;var windows=(int)N(policy["consecutiveWindows"]);var p=new Dictionary<string,object?>{{"start",end-windows*width},{"end",end},{"window",width}};
        var filter=query==null?"environment='production'":Filters(query,p);var dims=new[]{"project","app","environment","route","action","metric","pageSize"};
        var rows=await ch.QueryAsync($"SELECT project,app,environment,route,action,metric,page_size AS pageSize,intDiv(toUnixTimestamp(occurred_at),{{window:UInt32}})*{{window:UInt32}} AS window,{Bucket} AS bucket,count() AS n,max(value) AS maximum FROM {Raw} FINAL WHERE sample_class='baseline' AND occurred_at>=toDateTime({{start:UInt32}},'UTC') AND occurred_at<toDateTime({{end:UInt32}},'UTC') AND {filter} GROUP BY project,app,environment,route,action,metric,page_size,window,bucket LIMIT 100001",p);if(rows.Count>100000)throw new InvalidOperationException("性能告警窗口维度超限");
        foreach(var group in rows.GroupBy(r=>Identity(r,dims)).OrderBy(g=>g.Key,StringComparer.Ordinal))
        {
            var first=group.First();var metric=S(first["metric"]);var thresholdNode=policy["thresholds"]?[metric];if(thresholdNode==null||!config["projects"]!.AsArray().Any(p=>S(p?["id"])==S(first["project"])&&p?["enabled"]?.GetValue<bool>()==true))continue;
            var periods=group.GroupBy(r=>S(r["window"])).Select(period=>{var g=new Group();foreach(var r in period){g.Count+=(long)N(r["n"]);g.Max=Math.Max(g.Max,N(r["maximum"]));g.Bins.Add(((uint)N(r["bucket"]),(long)N(r["n"])));}return g;}).ToList();if(periods.Count!=windows||periods.Any(p=>p.Count<N(policy["minSamples"])))continue;
            var values=periods.Select(p=>Quantile(p,.75,metric)).ToList();var threshold=N(thresholdNode);var state=values.All(v=>v>threshold)?"breach":values.All(v=>v<=threshold)?"healthy":"";if(state=="")continue;var row=new JsonObject();foreach(var f in dims)row[f]=first[f]?.DeepClone();row["pageSize"]=N(first["pageSize"]);row["threshold"]=threshold;row["count"]=periods.Sum(x=>x.Count);row["p75"]=values.Max();row["state"]=state;row["windowEnd"]=DateTimeOffset.FromUnixTimeSeconds(end).ToString("yyyy-MM-ddTHH:mm:ssZ");row["windows"]=windows;output.Add(row);
        }return output;
    }
    public async Task PublishAlertsAsync(string token)
    {
        var config=await GetConfigAsync();var policy=config["alerts"]!;if(config["enabled"]!.GetValue<bool>()!=true||policy["enabled"]!.GetValue<bool>()!=true)return;
        var stateRound=AlertStateRound(config,Now/((long)N(policy["windowMinutes"])*60));var round=stateRound+":"+(await redis.StringGetAsync(RedisKeys.FrontendRevision)).ToString();if((await redis.StringGetAsync(RedisKeys.FrontendAlertRound))==round)return;
        foreach(var row in await AlertsAsync(config))
        {
            if((long)await redis.ScriptEvaluateAsync("if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('EXPIRE',KEYS[1],60) end return 0",[RedisKeys.FrontendLease],[token])!=1)return;
            var id=Hash(Identity(row,["project","app","environment","route","action","metric","pageSize"]))[..32];var prefix=stateRound+":"+S(row["state"])+":";var prior=(await redis.HashGetAsync(RedisKeys.FrontendAlertStates,id)).ToString();if(prior.StartsWith(prefix,StringComparison.Ordinal))continue;
            var previous=await db.Queryable<FrontendAlertEntity>().Where(x=>x.Id==id).FirstAsync();if(S(row["state"])=="breach"||previous!=null)await db.Storageable(new FrontendAlertEntity{Id=id,State=S(row["state"]),Payload=row.ToJsonString(Json),UpdatedAt=DateTime.UtcNow}).ExecuteCommandAsync();
            await redis.HashSetAsync(RedisKeys.FrontendAlertStates,id,prefix+Now);await redis.KeyExpireAsync(RedisKeys.FrontendAlertStates,TimeSpan.FromDays(31));
        }
        await redis.ScriptEvaluateAsync("if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('SET',KEYS[2],ARGV[2],'EX',86400) end return 0",[RedisKeys.FrontendLease,RedisKeys.FrontendAlertRound],[token,round]);
        var before=DateTime.UtcNow.AddDays(-30);var old=await db.Queryable<FrontendAlertEntity>().Where(x=>x.State=="healthy"&&x.UpdatedAt<before).OrderBy(x=>x.UpdatedAt).OrderBy(x=>x.Id).Take(1000).Select(x=>x.Id).ToListAsync();if(old.Count>0)await db.Deleteable<FrontendAlertEntity>().Where(x=>old.Contains(x.Id)&&x.State=="healthy"&&x.UpdatedAt<before).ExecuteCommandAsync();
    }
    public async Task<JsonObject> AlertHistoryAsync(Dictionary<string,string> q)
    {
        var query=db.Queryable<FrontendAlertEntity>();foreach(var f in new[]{"project","app","environment"})if(q.TryGetValue(f,out var v)&&v!="")query=query.Where($"JSON_UNQUOTE(JSON_EXTRACT(`payload`,'$.{f}'))=@{f}",new SugarParameter[]{new("@"+f,v)});if(q.TryGetValue("state",out var state)&&state!="")query=query.Where(x=>x.State==state);var total=await query.CountAsync();var rows=await query.OrderBy("updated_at DESC,id ASC").Skip((int.Parse(q["page"])-1)*int.Parse(q["limit"])).Take(int.Parse(q["limit"])).ToListAsync();return new JsonObject{["total"]=total,["rows"]=JsonRows(rows.Select(r=>{var row=JsonNode.Parse(r.Payload)!.AsObject();row["id"]=r.Id;row["updatedAt"]=DateTime.SpecifyKind(r.UpdatedAt,DateTimeKind.Utc).ToString("yyyy-MM-ddTHH:mm:ss.fffZ");return row;}))};
    }
    private async Task CleanupAsync()
    {
        var round=(Now/3600).ToString();if((await redis.StringGetAsync(RedisKeys.FrontendCleanupRound))==round)return;await redis.StringSetAsync(RedisKeys.FrontendCleanupRound,round,TimeSpan.FromDays(2));
        var rows=await ch.QueryAsync($"SELECT toUnixTimestamp(h.hour) AS bucketHour,c.revision AS committedRevision FROM {Hourly} AS h INNER JOIN (SELECT hour,revision FROM {Commits} FINAL) AS c ON h.hour=c.hour WHERE h.revision<c.revision AND h.hour<toStartOfHour(now()) AND h.hour>=now()-INTERVAL 30 DAY GROUP BY h.hour,c.revision ORDER BY h.hour DESC LIMIT 24");
        if(rows.Count>0){var clauses=rows.Select(r=>$"(hour=toDateTime({(long)N(r["bucketHour"])},'UTC') AND revision<{(long)N(r["committedRevision"])})");await CommandAsync($"DELETE FROM {Hourly} WHERE "+string.Join(" OR ",clauses)+" SETTINGS lightweight_deletes_sync=0");}
        var errors=await redis.HashGetAllAsync(RedisKeys.FrontendErrors);var expired=errors.Where(x=>(long)x.Name<Now-31*86400).Select(x=>x.Name).ToArray();if(expired.Length>0)await redis.HashDeleteAsync(RedisKeys.FrontendErrors,expired);
        var states=await redis.HashGetAllAsync(RedisKeys.FrontendAlertStates);var ordered=states.OrderBy(x=>long.TryParse(x.Value.ToString().Split(':').Last(),out var t)?t:0).ToList();var remove=ordered.Where(x=>!long.TryParse(x.Value.ToString().Split(':').Last(),out var t)||t<Now-31*86400).Select(x=>x.Name).ToHashSet();if(ordered.Count-remove.Count>=10000)foreach(var entry in ordered.Take(Math.Max(1000,ordered.Count-9000)))remove.Add(entry.Name);if(remove.Count>0)await redis.HashDeleteAsync(RedisKeys.FrontendAlertStates,remove.ToArray());
    }
    public async Task MaintainAsync()
    {
        var token=Guid.NewGuid().ToString();if(!await redis.StringSetAsync(RedisKeys.FrontendLease,token,TimeSpan.FromSeconds(60),When.NotExists))return;
        try{try{await RebuildHourAsync();}catch(Exception e){log.LogError(e,"前端性能小时聚合失败");}if((await redis.StringGetAsync(RedisKeys.FrontendLease))==token)await PublishAlertsAsync(token);if((await redis.StringGetAsync(RedisKeys.FrontendLease))==token)await CleanupAsync();}finally{await redis.ScriptEvaluateAsync(ReleaseLua,[RedisKeys.FrontendLease],[token]);}
    }
    protected override async Task ExecuteAsync(CancellationToken stop)
    {if(appConfig.App.DisableCron)return;using var timer=new PeriodicTimer(TimeSpan.FromSeconds(10));try{while(await timer.WaitForNextTickAsync(stop)){try{await MaintainAsync();}catch(Exception e){log.LogError(e,"前端性能维护失败");}}}catch(OperationCanceledException)when(stop.IsCancellationRequested){}}
}
