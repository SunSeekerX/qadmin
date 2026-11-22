using System.Globalization;
using System.Text;
using global::System.Text.Json;
using global::System.Text.Json.Nodes;
using global::System.Text.RegularExpressions;
using QAdmin.Common;

namespace QAdmin.Modules.Monitor;

public static class FrontendRules
{
    public static readonly string[] Metrics = ["LCP","INP","CLS","FCP","TTFB","route_ready","action","http","longtask","loaf","dom_nodes","vue_components"];
    public static readonly JsonSerializerOptions Json = new() { Encoder = global::System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping };
    public static JsonObject DefaultConfig() => JsonNode.Parse("""{"enabled":true,"projects":[{"id":"qadmin","name":"qadmin","enabled":true,"origins":[]}],"alerts":{"enabled":true,"minSamples":20,"windowMinutes":15,"consecutiveWindows":2,"thresholds":{"INP":200,"LCP":2500,"CLS":0.1,"route_ready":2000,"action":1000,"http":2000}}}""")!.AsObject();
    public static string S(JsonNode? n) => n?.ToString() ?? "";
    public static double N(JsonNode? n) => double.TryParse(S(n), NumberStyles.Float, CultureInfo.InvariantCulture, out var v) ? v : 0;
    // Cross-runtime alert identities use shortest round-trip digits in plain decimal notation.
    // "G15" loses valid double precision, while "R" alone emits exponents such as 1E-06.
    public static string CanonicalNumber(double value)
    {
        Require(double.IsFinite(value),"canonical number");
        if(value==0)return "0";
        var text=value.ToString("R",CultureInfo.InvariantCulture);
        var exponentAt=text.IndexOfAny(['E','e']);
        if(exponentAt<0)return text.Contains('.')?text.TrimEnd('0').TrimEnd('.'):text;
        var mantissa=text[..exponentAt];var exponent=int.Parse(text[(exponentAt+1)..],CultureInfo.InvariantCulture);
        var sign=mantissa.StartsWith('-')?"-":"";mantissa=mantissa.TrimStart('-','+');
        var point=mantissa.IndexOf('.');if(point<0)point=mantissa.Length;
        var digits=mantissa.Replace(".","");point+=exponent;
        var expanded=point<=0?"0."+new string('0',-point)+digits:point>=digits.Length?digits+new string('0',point-digits.Length):digits.Insert(point,".");
        if(expanded.Contains('.'))expanded=expanded.TrimEnd('0').TrimEnd('.');
        return sign+expanded;
    }
    public static string AlertSignature(JsonObject config)
    {
        var policy=config["alerts"]!;
        var thresholds=string.Join(',',policy["thresholds"]!.AsObject().OrderBy(p=>p.Key,StringComparer.Ordinal).Select(p=>p.Key+"="+CanonicalNumber(N(p.Value))));
        var projects=string.Join(',',config["projects"]!.AsArray().Where(p=>p?["enabled"]?.GetValue<bool>()==true).Select(p=>S(p!["id"])).Order(StringComparer.Ordinal));
        return string.Join(';',policy["enabled"]!.GetValue<bool>()?"true":"false",CanonicalNumber(N(policy["windowMinutes"])),CanonicalNumber(N(policy["minSamples"])),CanonicalNumber(N(policy["consecutiveWindows"])),thresholds,projects);
    }
    public static string AlertStateRound(JsonObject config,long windowIndex)
        => Convert.ToHexString(global::System.Security.Cryptography.SHA256.HashData(Encoding.UTF8.GetBytes(AlertSignature(config)))).ToLowerInvariant()+":"+windowIndex.ToString(CultureInfo.InvariantCulture);
    public static JsonArray JsonRows(IEnumerable<JsonObject> rows) => new(rows.Select(x => (JsonNode)x.DeepClone()).ToArray());
    public static void Require(bool valid, string field) { if (!valid) throw new ApiException("前端性能参数无效: " + field,400); }
    public static string Text(JsonNode? value,string field,int max,bool empty=false)
    {
        Require(value is JsonValue j && j.TryGetValue<string>(out _),field);
        var s=S(value); Require((empty || s.Length>0) && Encoding.UTF8.GetByteCount(s)<=max && !s.Any(c=>c<32||c==127),field);return s;
    }
    public static string Identifier(JsonNode? value,string field,int max,bool empty=false)
    {var s=Text(value,field,max,empty);Require(s.Length==0||Regex.IsMatch(s,"^[A-Za-z0-9][A-Za-z0-9_.:-]*$"),field);return s;}
    public static double Number(JsonNode? value,string field,double min,double max,bool integer=false)
    {Require(value is JsonValue && value.GetValueKind()==JsonValueKind.Number,field);var v=N(value);Require(double.IsFinite(v)&&v>=min&&v<=max&&(!integer||Math.Truncate(v)==v),field);return v;}
    public static bool Boolean(JsonNode? value,string field){Require(value is JsonValue j&&j.TryGetValue<bool>(out _),field);return value!.GetValue<bool>();}
    public static string Origin(string input)
    {if(!Uri.TryCreate(input,UriKind.Absolute,out var uri)||!new[]{"http","https"}.Contains(uri.Scheme)||uri.UserInfo!=""||uri.AbsolutePath!="/"||uri.Query!=""||uri.Fragment!="")throw new ApiException("来源必须是HTTP(S) Origin",400);return uri.GetLeftPart(UriPartial.Authority).ToLowerInvariant();}
    public static bool OriginAllowed(JsonObject config,string project,string origin,string own)
    {
        if(config["enabled"]?.GetValue<bool>()!=true)return false;
        var p=config["projects"]!.AsArray().OfType<JsonObject>().FirstOrDefault(p=>S(p["id"])==project&&p["enabled"]!.GetValue<bool>());
        if(p==null)return false;try{var normalized=Origin(origin);var origins=p["origins"]!.AsArray();return origins.Count==0?normalized==Origin(own):origins.Any(o=>S(o)==normalized);}catch(ApiException){return false;}
    }
    public static JsonObject ValidateConfig(JsonObject input)
    {
        var enabled=Boolean(input["enabled"],"enabled");Require(input["projects"] is JsonArray projects&&projects.Count is >0 and <=32,"projects");var ids=new HashSet<string>();var output=new JsonArray();
        foreach(var node in input["projects"]!.AsArray())
        {Require(node is JsonObject,"project");var p=node!.AsObject();var id=Identifier(p["id"],"project.id",64);Require(ids.Add(id),"duplicate project");Require(p["origins"] is JsonArray origins&&origins.Count<=20,"origins");output.Add(new JsonObject{["id"]=id,["name"]=Text(p["name"],"name",128),["enabled"]=Boolean(p["enabled"],"project.enabled"),["origins"]=new JsonArray(p["origins"]!.AsArray().Select(o=>Origin(Text(o,"origin",256))).Distinct().Select(o=>(JsonNode?)JsonValue.Create(o)).ToArray())});}
        Require(input["alerts"] is JsonObject,"alerts");var a=input["alerts"]!.AsObject();Require(a["thresholds"] is JsonObject,"thresholds");var thresholds=new JsonObject();foreach(var pair in a["thresholds"]!.AsObject()){Require(Metrics.Contains(pair.Key),"metric");thresholds[pair.Key]=Number(pair.Value,"threshold",.000001,86400000);}
        return new JsonObject{["enabled"]=enabled,["projects"]=output,["alerts"]=new JsonObject{["enabled"]=Boolean(a["enabled"],"alerts.enabled"),["minSamples"]=Number(a["minSamples"],"minSamples",2,100000,true),["windowMinutes"]=Number(a["windowMinutes"],"windowMinutes",5,60,true),["consecutiveWindows"]=Number(a["consecutiveWindows"],"consecutiveWindows",2,4,true),["thresholds"]=thresholds}};
    }
    private static JsonObject Metadata(JsonNode? value,bool numeric)
    {
        if(value==null)return new();Require(value is JsonObject obj&&obj.Count<=(numeric?12:16),"metadata");var result=new JsonObject();foreach(var p in value!.AsObject()){Identifier(JsonValue.Create(p.Key),"metadata.key",64);if(numeric)result[p.Key]=Number(p.Value,"duration",0,86400000);else if(p.Value is JsonValue v&&v.TryGetValue<bool>(out var b))result[p.Key]=b;else if(p.Value is JsonValue n&&n.TryGetValue<double>(out _))result[p.Key]=Number(p.Value,"metadata.number",-86400000,86400000);else result[p.Key]=Text(p.Value,"metadata.text",256,true);}Require(Encoding.UTF8.GetByteCount(result.ToJsonString(Json))<=4096,"metadata bytes");return result;
    }
    public static JsonObject Batch(JsonObject input)
    {
        Require(Encoding.UTF8.GetByteCount(input.ToJsonString(Json))<=65536,"64KiB");Require(input["events"] is JsonArray events&&events.Count is >0 and <=50,"events");
        var batch=new JsonObject();foreach(var f in new[]{"project","app","environment","sessionId"})batch[f]=Identifier(input[f],f,f=="project"?64:f=="sessionId"?128:32);batch["release"]=Text(input["release"],"release",128,true);
        var rows=new JsonArray();var ids=new HashSet<string>();var now=DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
        foreach(var node in input["events"]!.AsArray())
        {Require(node is JsonObject,"event");var e=node!.AsObject();var id=Identifier(e["id"],"id",128);Require(ids.Add(id),"duplicate id");var occurred=Number(e["occurredAt"],"occurredAt",now-29*86400000L,now+60000,true);var updated=Number(e["updatedAt"],"updatedAt",occurred,now+60000,true);var metric=Text(e["metric"],"metric",32);Require(Metrics.Contains(metric),"metric");var sample=Text(e["sampleClass"],"sampleClass",16);Require(new[]{"baseline","diagnostic"}.Contains(sample),"sampleClass");var device=Text(e["device"],"device",16);Require(new[]{"desktop","mobile","tablet","unknown"}.Contains(device),"device");var route=Text(e["route"],"route",256);Require(route.StartsWith('/')&&!route.Contains('?')&&!route.Contains('#'),"route");var caps=e["capabilities"]??new JsonArray();Require(caps is JsonArray cap&&cap.Count<=20,"capabilities");
            rows.Add(new JsonObject{["id"]=id,["occurredAt"]=occurred,["updatedAt"]=updated,["metric"]=metric,["value"]=Number(e["value"],"value",0,86400000),["sampleClass"]=sample,["sampleRate"]=Number(e["sampleRate"],"sampleRate",double.Epsilon,1),["route"]=route,["action"]=Identifier(e["action"]??JsonValue.Create(""),"action",128,true),["device"]=device,["browser"]=Identifier(e["browser"],"browser",32),["pageSize"]=Number(e["pageSize"]??JsonValue.Create(0),"pageSize",0,1000,true),["status"]=Number(e["status"]??JsonValue.Create(0),"status",0,65535,true),["requestId"]=Identifier(e["requestId"]??JsonValue.Create(""),"requestId",128,true),["traceId"]=Identifier(e["traceId"]??JsonValue.Create(""),"traceId",128,true),["durationParts"]=Metadata(e["durationParts"],true),["attribution"]=Metadata(e["attribution"],false),["capabilities"]=new JsonArray(caps.AsArray().Select(c=>(JsonNode?)JsonValue.Create(Text(c,"capability",64))).ToArray())});
        }
        batch["events"]=rows;return batch;
    }
    public static Dictionary<string,string> Query(IQueryCollection input)
    {
        var q=new Dictionary<string,string>{{"project","qadmin"},{"environment","production"},{"hours","24"},{"page","1"},{"limit","50"},{"order","desc"}};
        foreach(var f in new[]{"project","app","environment","route","action","metric","release","device","browser","sampleClass","sort","order","state","hours","page","limit","pageSize"})if(input.TryGetValue(f,out var values)){Require(values.Count==1,f);q[f]=values[0]??"";}
        foreach(var pair in new[]{("hours",1,4320),("page",1,10000),("limit",1,1000),("pageSize",0,1000)})if(q.TryGetValue(pair.Item1,out var s)){Require(int.TryParse(s,out var v)&&v>=pair.Item2&&v<=pair.Item3,pair.Item1);}
        foreach(var f in new[]{"project","app","environment","action","browser"})if(q.TryGetValue(f,out var v)&&v!="")Identifier(JsonValue.Create(v),f,f=="action"?128:f=="project"?64:32);
        foreach(var f in new[]{"route","release"})if(q.TryGetValue(f,out var v))Text(JsonValue.Create(v),f,f=="route"?256:128,true);
        if(q.TryGetValue("metric",out var m)&&m!="")Require(Metrics.Contains(m),"metric");Require(q["order"] is "asc" or "desc","order");
        foreach(var pair in new[]{("sampleClass",new[]{"baseline","diagnostic"}),("device",new[]{"desktop","mobile","tablet","unknown"}),("state",new[]{"breach","healthy"})})if(q.TryGetValue(pair.Item1,out var s)&&s!="")Require(pair.Item2.Contains(s),pair.Item1);
        return q;
    }
}
