using System.Text;
using System.Text.Json;
using Microsoft.AspNetCore.Mvc;
using Microsoft.AspNetCore.Mvc.Controllers;
using Microsoft.AspNetCore.Mvc.Filters;
using SqlSugar;
using StackExchange.Redis;
using ClientInfo = QAdmin.Common.ClientInfo;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Infrastructure.Redis;

namespace QAdmin.Middleware;

// 数据权限片段读取助手
public static class DataScopeContext
{
    public const string Key = "dataScope";
    public static string Get(HttpContext ctx) => ctx.Items.TryGetValue(Key, out var v) ? v as string ?? "" : "";
}

// ===== 权限校验（授权过滤器） =====
public sealed class PermissionFilter : IAsyncAuthorizationFilter
{
    private readonly AuthCache _cache;
    public PermissionFilter(AuthCache cache) => _cache = cache;

    public async Task OnAuthorizationAsync(AuthorizationFilterContext context)
    {
        var attr = context.ActionDescriptor.EndpointMetadata.OfType<RequiresPermissionsAttribute>().LastOrDefault();
        if (attr == null) return;

        var uid = context.HttpContext.UserId();
        var perms = await _cache.GetPermissionsAsync(uid);
        if (perms.Contains("*:*:*")) return;

        bool ok = attr.Logical == Logical.And
            ? attr.Perms.All(perms.Contains)
            : attr.Perms.Any(perms.Contains);
        if (!ok)
            // 对齐 NestJS：权限不足抛 ApiException(msg) → body code=500 + HTTP 200（不走真实 403 状态码）
            context.Result = JsonContent(500, "没有权限，请联系管理员授权", 200);
    }

    internal static ContentResult JsonContent(int code, string msg, int http) => new()
    {
        Content = $"{{\"code\":{code},\"msg\":\"{msg}\"}}",
        ContentType = "application/json; charset=utf-8",
        StatusCode = http,
    };
}

// ===== 演示环境写守卫（对齐 NestJS DemoEnvironmentGuard）=====
// IsDemoEnv=true 时拒绝非 GET 写操作，放过 login/logout/heartbeat
public sealed class DemoEnvironmentFilter : IAsyncAuthorizationFilter
{
    private readonly QAdmin.Config.AppConfig _cfg;
    public DemoEnvironmentFilter(QAdmin.Config.AppConfig cfg) => _cfg = cfg;

    public Task OnAuthorizationAsync(AuthorizationFilterContext context)
    {
        if (!_cfg.App.IsDemoEnv) return Task.CompletedTask;
        var ctx = context.HttpContext;
        if (HttpMethods.IsGet(ctx.Request.Method)) return Task.CompletedTask;
        var path = ctx.Request.Path.Value ?? "";
        var prefix = _cfg.App.ApiPrefix;
        if (HttpMethods.IsPost(ctx.Request.Method) && path == $"{prefix}/session/heartbeat") return Task.CompletedTask;
        if (path == $"{prefix}/login" || path == $"{prefix}/logout") return Task.CompletedTask;
        context.Result = PermissionFilter.JsonContent(500, "演示环境,不允许操作", 200);
        return Task.CompletedTask;
    }
}

// ===== 数据权限：生成 WHERE 片段注入 Items["dataScope"] =====
public sealed class DataScopeFilter : IAsyncActionFilter
{
    private readonly AuthCache _cache;
    public DataScopeFilter(AuthCache cache) => _cache = cache;

    public async Task OnActionExecutionAsync(ActionExecutingContext context, ActionExecutionDelegate next)
    {
        var attr = context.ActionDescriptor.EndpointMetadata.OfType<DataScopeAttribute>().LastOrDefault();
        if (attr != null)
        {
            var ctx = context.HttpContext;
            var roles = await _cache.GetRolesAsync(ctx.UserId());
            ctx.Items[DataScopeContext.Key] = BuildScope(roles, attr.DeptAlias, attr.UserAlias, ctx.UserId(), ctx.DeptId());
        }
        await next();
    }

    // 字节级复刻 NestJS interceptors.ts setDataScope：
    // - admin 角色 → 跳过循环，兜底 (userAlias.user_id = userId)（自引用，非"无过滤"——这是 NestJS 现状）
    // - 非 admin 含 dataScope='1' → 返回空（service 不加 WHERE，即全部数据）
    // - 否则各角色 OR 累加，最终为空再兜底自引用
    // 空串语义 = 不追加过滤（对应 NestJS request.dataScope 未设置）
    public static string BuildScope(List<RoleScope> roles, string deptAlias, string userAlias, long userId, string? deptIdStr)
    {
        var hasDept = int.TryParse(deptIdStr, out var deptId);
        var sb = new StringBuilder();
        var isAdmin = roles.Any(r => r.RoleKey == "admin");
        if (!isAdmin)
        {
            foreach (var role in roles)
            {
                switch (role.DataScope)
                {
                    case "1": return ""; // 全部数据权限：不追加过滤
                    case "2":
                        sb.Append($" OR {deptAlias}.dept_id IN ( SELECT dept_id FROM sys_role_dept WHERE role_id = {role.RoleId} )");
                        break;
                    case "3":
                        sb.Append(hasDept ? $" OR {deptAlias}.dept_id = {deptId}" : $" OR {userAlias}.user_id = {userId}");
                        break;
                    case "4":
                        sb.Append(hasDept
                            ? $" OR {deptAlias}.dept_id IN ( SELECT dept_id FROM sys_dept WHERE concat('.',mpath) like '%.{deptId}.%')"
                            : $" OR {userAlias}.user_id = {userId}");
                        break;
                    case "5":
                        sb.Append($" OR {userAlias}.user_id = {userId}");
                        break;
                }
            }
        }
        var s = sb.ToString();
        if (s.Length == 0) s = $" OR {userAlias}.user_id = {userId}"; // fail-closed（admin 也走这里）
        return "(" + s[4..] + ")";
    }
}

// ===== 防重复提交 =====
public sealed class RepeatSubmitFilter : IAsyncActionFilter
{
    private readonly IConnectionMultiplexer _mux;
    public RepeatSubmitFilter(IConnectionMultiplexer mux) => _mux = mux;

    public async Task OnActionExecutionAsync(ActionExecutingContext context, ActionExecutionDelegate next)
    {
        var attr = context.ActionDescriptor.EndpointMetadata.OfType<RepeatSubmitAttribute>().LastOrDefault();
        if (attr == null) { await next(); return; }

        var ctx = context.HttpContext;
        var uid = ctx.UserId();
        var method = ctx.Request.Method;
        var path = ctx.Request.Path.Value ?? "";
        var argsJson = JsonSerializer.Serialize(context.ActionArguments);
        var hash = CryptoUtil.Md5Hex(method + path + argsJson + ctx.Request.QueryString.Value);
        var key = RedisKeys.RepeatSubmit($"{uid}:{method}:{path}");

        var db = _mux.GetDatabase();
        var existing = await db.StringGetAsync(key);
        if (!existing.IsNullOrEmpty && existing == hash)
        {
            context.Result = PermissionFilter.JsonContent(500, "请求过于频繁，请稍后重试", 200);
            return;
        }
        await db.StringSetAsync(key, hash, TimeSpan.FromSeconds(attr.Interval));
        await next();
    }
}

// ===== 操作日志（在 ResponseWrap 之前读取原始结果） =====
public sealed class OperationLogFilter : IAsyncActionFilter
{
    private readonly ISqlSugarClient _db;
    public OperationLogFilter(ISqlSugarClient db) => _db = db;

    public async Task OnActionExecutionAsync(ActionExecutingContext context, ActionExecutionDelegate next)
    {
        var executed = await next();

        var attr = context.ActionDescriptor.EndpointMetadata.OfType<LogAttribute>().LastOrDefault();
        if (attr == null) return;
        var ctx = executed.HttpContext;
        if (ctx.UserId() == 0) return;

        var cad = context.ActionDescriptor as ControllerActionDescriptor;
        var ip = ClientInfo.GetIp(ctx);
        var log = new OperLog
        {
            Title = attr.Title,
            BusinessType = attr.BusinessType,
            RequestMethod = ctx.Request.Method.ToUpperInvariant(),
            Method = cad != null ? $"{cad.ControllerName}.{cad.ActionName}()" : "",
            OperatorType = "1",
            OperName = ctx.UserName(),
            DeptName = ctx.DeptName(),
            OperUrl = ctx.Request.Path.Value ?? "",
            OperIp = ip,
            OperLocation = ClientInfo.GetLocation(ip),
            OperTime = DateTime.UtcNow,
        };

        if (attr.SaveRequest)
        {
            // 写库前按字段名 denylist 脱敏，防密码/第三方密钥落 oper_param（对齐 NestJS scrubSensitiveData）
            var param = LogScrub.SerializeScrubbed(new
            {
                @params = context.RouteData.Values,
                query = ctx.Request.Query.ToDictionary(k => k.Key, v => v.Value.ToString()),
                body = context.ActionArguments,
            }, JsonConfig.Options);
            log.OperParam = Truncate(param, 2000);
        }

        if (executed.Exception != null)
        {
            log.Status = 1;
            log.ErrorMsg = Truncate(executed.Exception.Message, 2000);
        }
        else
        {
            log.Status = 0;
            if (attr.SaveResponse && executed.Result is ObjectResult or && or.Value != null)
                log.JsonResult = Truncate(JsonSerializer.Serialize(or.Value, JsonConfig.Options), 2000);
        }

        // fire-and-forget：SqlSugarScope 线程安全，失败打印堆栈
        _ = Task.Run(async () =>
        {
            try { await _db.Insertable(log).ExecuteCommandAsync(); }
            catch (Exception e) { Serilog.Log.ForContext<OperationLogFilter>().Warning(e, "操作日志写入失败"); }
        });
    }

    private static string Truncate(string s, int max) => s.Length <= max ? s : s[..max];
}
