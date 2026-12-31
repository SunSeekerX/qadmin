using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using Serilog;
using SqlSugar;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Config;
using QAdmin.Infrastructure.Db;
using QAdmin.Infrastructure.Jwt;
using QAdmin.Infrastructure.Redis;
using QAdmin.Infrastructure.Worker;
using QAdmin.Middleware;

if (args.Contains("--frontend-self-test", StringComparer.Ordinal))
{
    QAdmin.Modules.Monitor.FrontendContractChecks.Run();
    return;
}
if (args.Contains("--worker-stream-self-test", StringComparer.Ordinal))
{
    await QAdmin.Modules.Monitor.WorkerStreamChecks.RunAsync();
    return;
}
if (args.Contains("--frontend-fixture", StringComparer.Ordinal))
{
    await QAdmin.Modules.Monitor.FrontendFixture.RunAsync(args);
    return;
}

var env = Environment.GetEnvironmentVariable("APP_ENV") ?? "Development";
var envFile = char.ToUpperInvariant(env[0]) + env[1..]; // development → Development

var builder = WebApplication.CreateBuilder(args);
builder.Configuration
    .AddJsonFile("appsettings.json", optional: true, reloadOnChange: false)
    .AddJsonFile($"appsettings.{envFile}.json", optional: false, reloadOnChange: false)
    .AddEnvironmentVariables();

var cfg = builder.Configuration.Get<AppConfig>() ?? throw new InvalidOperationException("配置加载失败");

if (int.TryParse(Environment.GetEnvironmentVariable("TOKEN_PERIOD"), out var period)) cfg.App.TokenPeriod = period;
if (int.TryParse(Environment.GetEnvironmentVariable("ADMIN_SESSION_MAX_PERIOD"), out var max)) cfg.App.AdminSessionMaxPeriod = max;
if (int.TryParse(Environment.GetEnvironmentVariable("ADMIN_SESSION_IDLE_PERIOD"), out var idle)) cfg.App.AdminSessionIdlePeriod = idle;

// ===== 日志 =====
// 行格式统一 [C#] PID  - YYYY/MM/DD HH:mm:ss  LEVEL [ctx] message（对齐 llysc/NestJS，见 NestLogFormatter）；
// Warning 及以上分流 stderr，容器 entrypoint tee 落盘 app.log/err.log 并轮转
var logCfg = new LoggerConfiguration()
    .MinimumLevel.Is(cfg.App.IsDev ? Serilog.Events.LogEventLevel.Debug : Serilog.Events.LogEventLevel.Information)
    .Enrich.FromLogContext()
    .WriteTo.Console(formatter: new NestLogFormatter(), standardErrorFromLevel: Serilog.Events.LogEventLevel.Warning);
if (cfg.App.DevLog)
    logCfg.WriteTo.File($"../../server_data/shared/logs/cs/app.log", rollingInterval: RollingInterval.Day);
Log.Logger = logCfg.CreateLogger();
builder.Host.UseSerilog();

// ===== DI =====
var services = builder.Services;
QAdmin.Infrastructure.Tenant.TenantContext.Enabled = cfg.App.TenantEnable; // 多租户横切开关
services.AddSingleton(cfg);
services.AddSingleton<IConnectionMultiplexer>(_ => ConnectionMultiplexer.Connect(cfg.Redis.ConnectionString));
services.AddDb();
services.AddSingleton<JwtService>();
services.AddScoped<SessionValidator>();
services.AddSingleton<AuthCache>();
services.AddSingleton<DistributedLock>();
services.AddSingleton<WorkerRegistry>();
services.AddSingleton<QAdmin.Infrastructure.Ws.WebSocketService>(); // WS 定向推送
// ClickHouse 共享客户端（HTTP，弱依赖）：单例 + 托管服务做后台探活（启动不阻塞，CH 不可用降级 503）
services.AddSingleton<QAdmin.Infrastructure.ClickHouse.ClickHouseClient>();
services.AddHostedService(sp => sp.GetRequiredService<QAdmin.Infrastructure.ClickHouse.ClickHouseClient>());
services.AddHttpClient();                                   // social OAuth / sms HTTP 调用
// nav check-url SSRF 探针客户端：禁自动重定向（防绕过内网黑名单），超时在调用处用 CTS 控制
services.AddHttpClient("nav_probe").ConfigurePrimaryHttpMessageHandler(() =>
    new HttpClientHandler { AllowAutoRedirect = false });
services.AddHostedService<WorkerHeartbeatService>();
services.AddSingleton<QAdmin.Modules.Monitor.WorkerStreamFeed>();
services.AddHostedService(sp => sp.GetRequiredService<QAdmin.Modules.Monitor.WorkerStreamFeed>());
services.AddSingleton<QAdmin.Modules.Monitor.JobSchedulerService>();
services.AddHostedService(sp => sp.GetRequiredService<QAdmin.Modules.Monitor.JobSchedulerService>());
services.AddHostedService<QAdmin.Modules.Infra.ApiLogCleanupService>(); // API 日志定时清理（分布式锁）
services.AddHostedService<QAdmin.Modules.Monitor.ResourceCollectorService>(); // 资源采集：表大小(6h)/Redis 内存(1h)，分布式锁
services.AddSingleton<QAdmin.Modules.Monitor.FrontendObservabilityService>();
services.AddHostedService(sp => sp.GetRequiredService<QAdmin.Modules.Monitor.FrontendObservabilityService>());
// CPU 采样跨 worker 指令总线：单例 + 托管服务（订阅须常驻，控制器也直接注入）
services.AddSingleton<QAdmin.Modules.Monitor.DiagProfileBusService>();
services.AddHostedService(sp => sp.GetRequiredService<QAdmin.Modules.Monitor.DiagProfileBusService>());

// 自动注册模块服务（QAdmin.Modules.*Service → scoped）
foreach (var t in typeof(Program).Assembly.GetTypes())
    if (t is { IsClass: true, IsAbstract: false } && t.Namespace?.StartsWith("QAdmin.Modules") == true
        && t.Name.EndsWith("Service") && !typeof(IHostedService).IsAssignableFrom(t))
        services.AddScoped(t);

// 代理压测服务：任务态存内存(本 worker) + Redis 停止信号订阅 + 优雅停机，必须单例（覆盖上面的 scoped 注册）
services.AddSingleton<QAdmin.Modules.Biz.ProxyStressService>();
// 代理统计写入缓冲（单例，并发安全 ring buffer）+ flush 托管服务（每 10s 批量落 CH，失败回填，关停 drain）
services.AddSingleton<QAdmin.Modules.Biz.ProxyStatsBuffer>();
services.AddHostedService<QAdmin.Modules.Biz.ProxyStatsFlushService>();
// 代理健康检查定时任务（分布式锁 leader 选举）
services.AddHostedService<QAdmin.Modules.Biz.ProxyHealthCheckService>();

services.AddControllers(o =>
{
    o.Conventions.Add(new GlobalRoutePrefixConvention(cfg.App.ApiPrefix));
    // 顺序：防重提交 → 数据权限 → 响应壳 → 操作日志（OnActionExecuted 反向：操作日志先读原始结果，再包壳）
    o.Filters.Add<GlobalExceptionFilter>();
    o.Filters.Add<DemoEnvironmentFilter>();
    o.Filters.Add<PermissionFilter>();
    o.Filters.Add<RepeatSubmitFilter>();
    o.Filters.Add<DataScopeFilter>();
    o.Filters.Add<ResponseWrapFilter>();
    o.Filters.Add<OperationLogFilter>();
}).AddJsonOptions(o =>
{
    o.JsonSerializerOptions.PropertyNamingPolicy = System.Text.Json.JsonNamingPolicy.CamelCase;
    o.JsonSerializerOptions.Converters.Add(new UtcDateTimeConverter());
    o.JsonSerializerOptions.Converters.Add(new NullableUtcDateTimeConverter());
});

// 模型绑定/校验失败统一走 VALIDATION_FAILED 信封（对齐 NestJS 全局 ValidationPipe exceptionFactory）：
// [ApiController] 默认会把 ?days=abc 这类绑定失败直接吐 ProblemDetails 400，绕过项目信封；这里改写成 { code:400, msg, errCode:VALIDATION_FAILED }。
// msg 粒度对齐 NestJS validationError：按出错字段名做 {property}，并据该字段真实 CLR 类型推断约束名（bool→isBoolean / 整型→isInt / 浮点→isNumber / enum→isEnum），翻对应具体文案，
// 不硬套单一约束（否则 bool 等非整型参数会误报"必须是整数"）。复用 BizErrors.ValidationError 保证与 i18n catalog/注册表同步（errCode 恒 VALIDATION_FAILED、status 400）。
services.Configure<Microsoft.AspNetCore.Mvc.ApiBehaviorOptions>(o =>
{
    o.InvalidModelStateResponseFactory = ctx =>
    {
        // 取首个出错字段名 → 末段做 property（与 NestJS DTO 属性名一致，如 days/limit/cronEnabled）
        var field = ctx.ModelState.FirstOrDefault(kv => kv.Value?.Errors.Count > 0).Key;
        var path = ValidationConstraintInfer.NormalizePath(field);
        var property = path.Count > 0 ? ValidationConstraintInfer.ToCamelCase(path[^1]) : "";
        // 据出错字段真实类型推断约束名（解析不到类型时回退 null → 通用 common.validation_failed）
        var constraint = ValidationConstraintInfer.FromField(ctx.ActionDescriptor, path);
        var ex = QAdmin.Modules.System.BizErrors.ValidationError(constraint, property);
        var body = new System.Text.Json.Nodes.JsonObject { ["code"] = ex.Code, ["msg"] = ex.Message };
        if (!string.IsNullOrEmpty(ex.BizCode)) body["errCode"] = ex.BizCode;
        return new Microsoft.AspNetCore.Mvc.ContentResult
        {
            Content = body.ToJsonString(JsonConfig.Options),
            ContentType = "application/json; charset=utf-8",
            StatusCode = ex.HttpStatus,
        };
    };
});

if (cfg.App.IsOpenDoc)
{
    services.AddEndpointsApiExplorer();
    services.AddSwaggerGen();
}

builder.WebHost.UseUrls($"http://0.0.0.0:{cfg.App.Port}");

var app = builder.Build();

// ===== 管道 =====
app.UseMiddleware<RequestLogMiddleware>();
app.UseMiddleware<LocaleMiddleware>();    // 请求级语言协商，写 LocaleContext，须在业务/鉴权之前
app.UseMiddleware<ThrottleMiddleware>();
app.UseMiddleware<QAdmin.Modules.Monitor.FrontendCorsMiddleware>();
app.UseWhen(ctx => !QAdmin.Modules.Monitor.FrontendCorsMiddleware.Matches(ctx.Request), branch => branch.UseCors(p => p.AllowAnyOrigin().AllowAnyHeader().AllowAnyMethod()));

// 未匹配路由 404 / 方法不匹配 405 统一吐 { code:404, msg } JSON 信封（对齐 NestJS "Cannot GET /path"）。
// 仅在响应体为空（框架默认空 body 的 404/405）时补写；已有信封的业务响应不动。405 归一为 404（对齐 NestJS 无 405 概念）。
app.UseStatusCodePages(async ctx =>
{
    var res = ctx.HttpContext.Response;
    if (res.StatusCode is 404 or 405 && !res.HasStarted)
    {
        res.StatusCode = 404;
        res.ContentType = "application/json; charset=utf-8";
        var req = ctx.HttpContext.Request;
        var body = new System.Text.Json.Nodes.JsonObject
        {
            ["code"] = 404,
            ["msg"] = $"Cannot {req.Method} {req.Path}",
        };
        await res.WriteAsync(body.ToJsonString(QAdmin.Common.JsonConfig.Options));
    }
});

// WebSocket：/ws，握手用 ?token= 或 Sec-WebSocket-Protocol 做 JWT 认证（对齐 NestJS WebsocketService）
app.UseWebSockets();
app.Map("/ws", async ctx =>
{
    if (!ctx.WebSockets.IsWebSocketRequest) { ctx.Response.StatusCode = 400; return; }
    var token = ctx.Request.Query["token"].FirstOrDefault()
                ?? ctx.Request.Headers["Sec-WebSocket-Protocol"].FirstOrDefault();
    if (string.IsNullOrEmpty(token)) { ctx.Response.StatusCode = 401; return; }
    JwtClaims claims;
    try
    {
        claims = await ctx.RequestServices.GetRequiredService<SessionValidator>().ValidateAsync(token);
    }
    catch (ApiException) { ctx.Response.StatusCode = 401; return; }
    using var ws = await ctx.WebSockets.AcceptWebSocketAsync();
    await ctx.RequestServices.GetRequiredService<QAdmin.Infrastructure.Ws.WebSocketService>().HandleAsync(claims, token, ws);
});

QAdmin.Modules.Infra.StaticFileSetup.UseUploadStaticFiles(app); // 上传目录静态访问 /upload（免鉴权、无 /api-cs 前缀）
app.UseRouting();
app.UseMiddleware<JwtAuthMiddleware>();   // 在 UseRouting 之后，能拿到端点元数据判断 [AllowAnonymous]
app.UseMiddleware<QAdmin.Modules.Infra.ApiAccessLogMiddleware>(); // 鉴权后记录每请求到 api_access_log
app.MapControllers();

// 根健康检查（无前缀、免鉴权）
app.MapGet("/", () => Results.Json(new { code = 200, msg = "Ok", serverTime = TimeUtil.BizNowString() }))
   .AllowAnonymous();

if (cfg.App.IsOpenDoc)
{
    var swaggerPrefix = cfg.App.ApiPrefix.TrimStart('/') + "/swagger";
    app.UseSwagger(c => c.RouteTemplate = swaggerPrefix + "/{documentName}/swagger.json");
    app.UseSwaggerUI(c =>
    {
        c.RoutePrefix = swaggerPrefix;
        c.SwaggerEndpoint("v1/swagger.json", "qadmin C# API");
    });
}

// ===== 启动 banner =====
var localIp = GetLocalIp();
Console.WriteLine();
Console.WriteLine($"     \x1b[36m[PID {Environment.ProcessId}] App running at:\x1b[0m");
Console.WriteLine($"     - APP_ENV:  \x1b[32m{cfg.App.Env}\x1b[0m");
Console.WriteLine($"     - Locale:   \x1b[32m{DateTime.Now}\x1b[0m");
Console.WriteLine($"     - 业务时区: \x1b[33m{TimeUtil.BizNowString()}\x1b[0m");
Console.WriteLine($"     - Local:    \x1b[32mhttp://localhost:{cfg.App.Port}{cfg.App.ApiPrefix}/\x1b[0m");
Console.WriteLine($"     - Network:  \x1b[32mhttp://{localIp}:{cfg.App.Port}{cfg.App.ApiPrefix}/\x1b[0m");
if (cfg.App.IsOpenDoc) Console.WriteLine($"     - Swagger:  \x1b[32mhttp://localhost:{cfg.App.Port}{cfg.App.ApiPrefix}/swagger\x1b[0m");
Console.WriteLine();

app.Run();

static string GetLocalIp()
{
    try
    {
        foreach (var ni in NetworkInterface.GetAllNetworkInterfaces())
        {
            if (ni.OperationalStatus != OperationalStatus.Up) continue;
            foreach (var ua in ni.GetIPProperties().UnicastAddresses)
            {
                var ip = ua.Address;
                if (ip.AddressFamily != AddressFamily.InterNetwork) continue;
                if (IPAddress.IsLoopback(ip)) continue;
                var bytes = ip.GetAddressBytes();
                if (bytes[0] == 169 && bytes[1] == 254) continue;
                return ip.ToString();
            }
        }
    }
    catch { /* ignore */ }
    return "127.0.0.1";
}

// CLR 类型 → class-validator 约束名（对齐 NestJS：绑定/转换失败对应哪个约束就翻哪个 validation.* 文案）。
// 出错字段类型从 action 顶层参数名匹配，匹配不到再在复杂 DTO 参数类型上按属性名（忽略大小写）反射查找；
// 解析不到或非下述类型时返回 null → BizErrors.ValidationError 回退通用 common.validation_failed，绝不硬套单一约束。
internal static class ValidationConstraintInfer
{
    public static List<string> NormalizePath(string? fieldName)
    {
        if (string.IsNullOrEmpty(fieldName)) return new();
        var raw = fieldName.Trim();
        if (raw.StartsWith("$.", StringComparison.Ordinal)) raw = raw[2..];
        else if (raw == "$") raw = "";
        if (string.IsNullOrEmpty(raw)) return new();
        var parts = raw.Split('.', StringSplitOptions.RemoveEmptyEntries);
        var path = new List<string>(parts.Length);
        foreach (var part in parts)
        {
            var normalized = StripIndexer(part);
            if (!string.IsNullOrEmpty(normalized)) path.Add(normalized);
        }
        return path;
    }

    public static string ToCamelCase(string name) =>
        string.IsNullOrEmpty(name) ? "" : char.ToLowerInvariant(name[0]) + name[1..];

    public static string? FromField(Microsoft.AspNetCore.Mvc.Abstractions.ActionDescriptor descriptor, List<string> path)
    {
        if (path.Count == 0) return null;
        Type? type = null;
        foreach (var p in descriptor.Parameters)
        {
            var candidate = ResolveTypeFromParameter(p.ParameterType, p.Name, path);
            if (candidate != null) { type = candidate; break; }
        }
        if (type == null) return null;
        type = UnwrapEnumerable(Nullable.GetUnderlyingType(type) ?? type); // 解包 int?/bool? 等
        if (type.IsEnum) return "isEnum";
        if (type == typeof(bool)) return "isBoolean";
        if (type == typeof(int) || type == typeof(long) || type == typeof(short) || type == typeof(byte)) return "isInt";
        if (type == typeof(double) || type == typeof(float) || type == typeof(decimal)) return "isNumber";
        return null; // 非上述类型：回退通用文案
    }

    private static string StripIndexer(string segment)
    {
        var bracket = segment.IndexOf('[');
        return bracket >= 0 ? segment[..bracket] : segment;
    }

    private static Type? ResolveTypeFromParameter(Type parameterType, string? parameterName, List<string> path)
    {
        if (path.Count == 0) return null;
        var start = 0;
        if (!string.IsNullOrEmpty(parameterName) && string.Equals(parameterName, path[0], StringComparison.OrdinalIgnoreCase))
            start = 1;
        var current = parameterType;
        if (start == path.Count) return current;
        for (var index = start; index < path.Count; index++)
        {
            current = UnwrapEnumerable(Nullable.GetUnderlyingType(current) ?? current);
            var prop = current.GetProperty(path[index],
                System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.IgnoreCase);
            if (prop == null) return null;
            current = prop.PropertyType;
        }
        return current;
    }

    private static Type UnwrapEnumerable(Type type)
    {
        if (type.IsArray)
        {
            var element = type.GetElementType();
            if (element != null) return element;
        }
        if (type.IsGenericType)
        {
            var generic = type.GetGenericTypeDefinition();
            if (generic == typeof(List<>) || generic == typeof(IList<>) || generic == typeof(IEnumerable<>))
                return type.GetGenericArguments()[0];
        }
        return type;
    }
}
