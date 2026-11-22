using System.Text.Json.Nodes;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.Primitives;
using QAdmin.Common;

namespace QAdmin.Modules.Monitor;

// Dependency-free contract checks invoked explicitly, without database/app startup.
public static class FrontendContractChecks
{
    public static void Run()
    {
        var checks=0;
        void Check(bool value,string name){if(!value)throw new InvalidOperationException(name);checks++;}
        void Reject(Action action,string name){try{action();}catch(ApiException e)when(e.Code==400){checks++;return;}throw new InvalidOperationException("accepted "+name);}
        var now=DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
        JsonObject Input()=>new(){["project"]="qadmin",["app"]="admin",["environment"]="production",["release"]="test",["sessionId"]="session",["events"]=new JsonArray(new JsonObject{["id"]="vital",["occurredAt"]=now,["updatedAt"]=now,["metric"]="INP",["value"]=300,["sampleClass"]="baseline",["sampleRate"]=1,["route"]="/test",["device"]="desktop",["browser"]="Chrome"})};
        var valid=FrontendRules.Batch(Input());Check(FrontendRules.N(valid["events"]![0]!["pageSize"])==0,"optional numeric defaults");
        foreach(var field in new[]{"sampleClass","device","metric","value","occurredAt","sampleRate"}){var bad=Input();bad["events"]![0]![field]=new JsonArray("unexpected");Reject(()=>FrontendRules.Batch(bad),field+" array");}
        var query=Input();query["events"]![0]!["route"]="/test?token=secret";Reject(()=>FrontendRules.Batch(query),"route query");
        var duplicate=Input();duplicate["events"]!.AsArray().Add(duplicate["events"]![0]!.DeepClone());Reject(()=>FrontendRules.Batch(duplicate),"duplicate id");
        var config=FrontendRules.DefaultConfig();Check(FrontendRules.OriginAllowed(config,"qadmin","https://example.test","https://example.test"),"same origin");Check(!FrontendRules.OriginAllowed(config,"qadmin","https://evil.test","https://example.test"),"cross origin reject");
        config["alerts"]!["thresholds"]=new JsonObject();Check(FrontendRules.ValidateConfig(config)["alerts"]!["thresholds"]!.AsObject().Count==0,"removed thresholds stay removed");
        var parameters=new QueryCollection(new Dictionary<string,StringValues>{{"limit","1000"}});Check(FrontendRules.Query(parameters)["limit"]=="1000","max page accepted");Reject(()=>FrontendRules.Query(new QueryCollection(new Dictionary<string,StringValues>{{"limit","1001"}})),"over-page");
        var fixturePath=Path.GetFullPath(Path.Combine(AppContext.BaseDirectory,"../../../../../tests/fixtures/frontend_observability/canonical_numbers.json"));
        var fixture=JsonNode.Parse(File.ReadAllText(fixturePath))!.AsObject();
        foreach(var row in fixture["cases"]!.AsArray().OfType<JsonObject>())Check(FrontendRules.CanonicalNumber(FrontendRules.N(row["input"]))==FrontendRules.S(row["canonical"]),"canonical: "+FrontendRules.S(row["name"]));
        var signatureCase=fixture["signatureCase"]!.AsObject();var signatureConfig=signatureCase["config"]!.AsObject();
        Check(FrontendRules.AlertSignature(signatureConfig)==FrontendRules.S(signatureCase["expectedSignature"]),"raw shared config signature");
        var normalizedConfig=FrontendRules.ValidateConfig(signatureConfig);
        Check(FrontendRules.AlertSignature(normalizedConfig)==FrontendRules.S(signatureCase["expectedSignature"]),"validated shared config signature");
        var stateRound=FrontendRules.AlertStateRound(normalizedConfig,(long)FrontendRules.N(signatureCase["windowIndex"]));
        Check(stateRound==FrontendRules.S(signatureCase["expectedStateRound"]),"shared alert round hash");
        Check(stateRound+":"+FrontendRules.S(signatureCase["dataRevision"])==FrontendRules.S(signatureCase["expectedDataRound"]),"shared data revision round");
        Console.WriteLine($"Frontend native C# contract checks passed: {checks}");
    }
}
