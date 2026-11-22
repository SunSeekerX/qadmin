using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.Monitor;

[ApiController]
[Route("monitor/frontend")]
public sealed class FrontendController(FrontendObservabilityService service) : ControllerBase
{
    private void Platform(){if(HttpContext.TenantId()!=0)throw new ApiException("仅平台超级管理员可操作",403);}
    private Dictionary<string,string> Query()=>FrontendRules.Query(Request.Query);
    [HttpPost("events"),AllowAnonymous,RequestSizeLimit(65536)]
    public async Task<object> Ingest()
    {
        if(!string.Equals(Request.ContentType?.Split(';')[0].Trim(),"application/json",StringComparison.OrdinalIgnoreCase))throw new ApiException("性能上报仅支持 application/json",415);
        using var buffer=new MemoryStream();var block=new byte[8192];
        try { while(true){var count=await Request.Body.ReadAsync(block,HttpContext.RequestAborted);if(count==0)break;if(buffer.Length+count>65536)throw new ApiException("性能上报超过64KiB",413);buffer.Write(block,0,count);} }
        catch(BadHttpRequestException e) when(e.StatusCode==413){throw new ApiException("性能上报超过64KiB",413);}
        JsonNode? input;try{input=JsonNode.Parse(buffer.ToArray());}catch(JsonException){throw new ApiException("性能上报JSON无效",400);}FrontendRules.Require(input is JsonObject,"body");
        return new{data=await service.IngestAsync(input!.AsObject(),Request.Headers.Origin.ToString(),FrontendCorsMiddleware.OwnOrigin(HttpContext),HttpContext.Connection.RemoteIpAddress?.ToString()??"unknown")};
    }
    [HttpGet("config"),RequiresPermissions("monitor:frontend:list")]
    public async Task<object> Config(){Platform();return new{data=await service.GetConfigAsync()};}
    [HttpPut("config"),RequiresPermissions("monitor:frontend:edit"),Log("前端性能监控",BusinessType.Update)]
    public async Task<object> Save([FromBody]JsonObject body){Platform();return new{data=await service.SaveConfigAsync(body)};}
    [HttpGet("summary"),RequiresPermissions("monitor:frontend:list")]
    public async Task<object> Summary(){Platform();return new{data=await service.SummaryAsync(Query())};}
    [HttpGet("events"),RequiresPermissions("monitor:frontend:list")]
    public async Task<object> Events(){Platform();return new{data=await service.EventsAsync(Query())};}
    [HttpGet("alerts"),RequiresPermissions("monitor:frontend:list")]
    public async Task<object> Alerts(){Platform();return new{data=await service.AlertHistoryAsync(Query())};}
}

public sealed class FrontendCorsMiddleware(RequestDelegate next)
{
    public static string OwnOrigin(HttpContext context)
    {
        var scheme=context.Request.Scheme;
        var peer=context.Connection.RemoteIpAddress;
        if(peer!=null&&global::System.Net.IPAddress.IsLoopback(peer)&&context.Request.Headers["X-Forwarded-Proto"]=="https")scheme="https";
        return scheme+"://"+context.Request.Host;
    }
    public static bool Matches(HttpRequest request)=>request.Path.Value?.EndsWith("/monitor/frontend/events",StringComparison.Ordinal)==true&&request.Method is "POST" or "OPTIONS";
    public async Task InvokeAsync(HttpContext context,FrontendObservabilityService service)
    {
        if(!Matches(context.Request)){await next(context);return;}
        try{
            var config=await service.GetConfigAsync();var origin=context.Request.Headers.Origin.ToString();var own=OwnOrigin(context);
            if(!config["projects"]!.AsArray().Any(p=>FrontendRules.OriginAllowed(config,FrontendRules.S(p!["id"]),origin,own))){context.Response.StatusCode=403;await context.Response.WriteAsJsonAsync(new{code=403,msg="来源未开启前端性能采集"});return;}
            context.Response.Headers.AccessControlAllowOrigin=origin;context.Response.Headers.Vary="Origin";context.Response.Headers.AccessControlAllowMethods="POST, OPTIONS";context.Response.Headers.AccessControlAllowHeaders="Content-Type";context.Response.Headers.AccessControlMaxAge="600";
            if(context.Request.Method=="OPTIONS"){context.Response.StatusCode=204;return;}await next(context);
        }catch(Exception e){if(context.Response.HasStarted)throw;context.RequestServices.GetRequiredService<ILogger<FrontendCorsMiddleware>>().LogError(e,"前端性能采集失败");context.Response.StatusCode=e is ApiException a?a.HttpStatus:503;await context.Response.WriteAsJsonAsync(new{code=context.Response.StatusCode,msg="前端性能采集暂不可用"});}
    }
}
