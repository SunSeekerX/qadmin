using System.Text.Json.Nodes;
using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Config;
using QAdmin.Infrastructure.Db;
using QAdmin.Infrastructure.ClickHouse;
using QAdmin.Infrastructure.Redis;
using QAdmin.Middleware;
using StackExchange.Redis;

namespace QAdmin.Modules.Monitor;

// Explicit test-only startup branch; never registered by the normal application.
public static class FrontendFixture
{
    public static async Task RunAsync(string[] args)
    {
        var database=Environment.GetEnvironmentVariable("DB_DATABASE")??"";
        if(Environment.GetEnvironmentVariable("DB_HOST")!="127.0.0.1"||!database.StartsWith("frontend_fixture_",StringComparison.Ordinal))throw new InvalidOperationException("Isolated local frontend fixture database required");
        var cfg=new AppConfig{App=new AppSection{DisableCron=Environment.GetEnvironmentVariable("FRONTEND_FIXTURE_BACKGROUND")!="1",Env="development",ApiPrefix="/api-cs"},Db=new DbSection{Host="127.0.0.1",Port=int.Parse(Environment.GetEnvironmentVariable("DB_PORT")!),User=Environment.GetEnvironmentVariable("DB_USER")??"root",Password=Environment.GetEnvironmentVariable("DB_PASSWORD")??"root",Database=database},Redis=new RedisSection{Host="127.0.0.1",Port=int.Parse(Environment.GetEnvironmentVariable("REDIS_PORT")!),Db=0,Password=Environment.GetEnvironmentVariable("REDIS_PASSWORD")??""},ClickHouse=new ClickHouseSection{Url=Environment.GetEnvironmentVariable("CLICKHOUSE_URL")!,User=Environment.GetEnvironmentVariable("CLICKHOUSE_USER")??"default",Password=Environment.GetEnvironmentVariable("CLICKHOUSE_PASSWORD")??"root",Database=database}};
        if(!Uri.TryCreate(cfg.ClickHouse.Url,UriKind.Absolute,out var uri)||!uri.IsLoopback)throw new InvalidOperationException("Local CH required");
        var builder=WebApplication.CreateBuilder(args);builder.Logging.ClearProviders();builder.Logging.AddConsole();builder.Services.AddSingleton(cfg);builder.Services.AddDb();builder.Services.AddSingleton<IConnectionMultiplexer>(_=>ConnectionMultiplexer.Connect(cfg.Redis.ConnectionString));builder.Services.AddSingleton<AuthCache>();builder.Services.AddHttpClient();builder.Services.AddSingleton<ClickHouseClient>();builder.Services.AddHostedService(sp=>sp.GetRequiredService<ClickHouseClient>());builder.Services.AddSingleton<FrontendObservabilityService>();
        builder.Services.AddControllers(o=>{o.Conventions.Add(new GlobalRoutePrefixConvention(cfg.App.ApiPrefix));o.Filters.Add<GlobalExceptionFilter>();o.Filters.Add<PermissionFilter>();o.Filters.Add<ResponseWrapFilter>();}).AddApplicationPart(typeof(FrontendController).Assembly);
        builder.Services.AddHostedService(sp=>sp.GetRequiredService<FrontendObservabilityService>());
        var app=builder.Build();app.UseMiddleware<FrontendCorsMiddleware>();app.UseRouting();app.Use(async(ctx,next)=>{if(ctx.Request.Method=="POST"&&ctx.Request.Path.Value!.EndsWith("/monitor/frontend/events")){await next();return;}var token=ctx.Request.Headers.Authorization.ToString().Replace("Bearer ","");var id=token switch{"fixture-admin"=>42,"fixture-read"=>43,"fixture-none"=>44,"fixture-tenant"=>45,_=>0};if(id==0){ctx.Response.StatusCode=401;return;}ctx.Items[CurrentUser.KeyUserId]=id;ctx.Items[CurrentUser.KeyTenantId]=id==45?9:0;await next();});app.MapControllers();
        var redis=app.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();foreach(var (id,permissions) in new[]{(42,"[\"monitor:frontend:list\",\"monitor:frontend:edit\"]"),(43,"[\"monitor:frontend:list\"]"),(44,"[]"),(45,"[\"*:*:*\"]")})await redis.StringSetAsync(RedisKeys.AdminPermissions(id),permissions);
        app.MapPost("/api-cs/fixture/maintain",async(HttpContext context)=>{if(context.UserId()!=42)return Results.StatusCode(403);await app.Services.GetRequiredService<FrontendObservabilityService>().MaintainAsync();return Results.Json(new{code=200});});
        await app.RunAsync("http://127.0.0.1:"+Environment.GetEnvironmentVariable("FRONTEND_FIXTURE_PORT"));
    }
}
