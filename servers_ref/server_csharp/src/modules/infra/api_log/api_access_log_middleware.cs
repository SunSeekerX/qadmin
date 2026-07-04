using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Nodes;
using SqlSugar;
using QAdmin.Common;
using QAdmin.Entities;

namespace QAdmin.Modules.Infra;

// API 访问日志中间件（对齐 NestJS ApiAccessLogInterceptor）。
// 每个请求异步记录访问日志，服务端异常（status>=500）额外记录错误日志。
// 热路径，写入一律 fire-and-forget；可用环境变量 API_ACCESS_LOG_ENABLE=false 关闭。
//
// 接线说明：需在 Program 的管道中放在 JwtAuthMiddleware 之后（这样能读到 HttpContext 的 userId，
// 且只记录通过鉴权进入 controller 的请求，与 NestJS 拦截器位于 guard 之后一致）：
//   app.UseMiddleware<JwtAuthMiddleware>();
//   app.UseMiddleware<ApiAccessLogMiddleware>();   // 新增
//   app.MapControllers();
// ApiLogService 已被自动注册为 scoped；中间件用 IServiceProvider 自建 scope 取它。
public sealed class ApiAccessLogMiddleware
{
    private readonly RequestDelegate _next;
    private readonly IServiceProvider _sp;

    // 对齐 NestJS：API_ACCESS_LOG_ENABLE !== 'false'（默认开启）
    private static readonly bool Enabled =
        Environment.GetEnvironmentVariable("API_ACCESS_LOG_ENABLE") != "false";

    public ApiAccessLogMiddleware(RequestDelegate next, IServiceProvider sp)
    {
        _next = next;
        _sp = sp;
    }

    public async Task Invoke(HttpContext ctx)
    {
        if (!Enabled) { await _next(ctx); return; }

        var sw = Stopwatch.StartNew();
        ctx.Request.EnableBuffering(); // 缓冲请求体供记录

        // 文件下载/导出（[Keep]）：不缓冲响应体，避免大文件/并发整文件吃进内存、延迟回写
        var isStreaming = ctx.GetEndpoint()?.Metadata.GetMetadata<KeepAttribute>() != null;
        if (isStreaming)
        {
            Exception? cap = null;
            try { await _next(ctx); }
            catch (Exception ex) { cap = ex; throw; }
            finally
            {
                sw.Stop();
                _ = Task.Run(() => Record(ctx, sw.ElapsedMilliseconds, "", cap));
            }
            return;
        }

        // JSON 响应：缓冲以解析最终 body 的 code/msg
        var originalBody = ctx.Response.Body;
        using var buffer = new MemoryStream();
        ctx.Response.Body = buffer;

        Exception? captured = null;
        try
        {
            await _next(ctx);
        }
        catch (Exception ex)
        {
            captured = ex;
            throw;
        }
        finally
        {
            sw.Stop();
            buffer.Position = 0;
            var bodyText = await new StreamReader(buffer).ReadToEndAsync();
            buffer.Position = 0;
            await buffer.CopyToAsync(originalBody);
            ctx.Response.Body = originalBody;
            _ = Task.Run(() => Record(ctx, sw.ElapsedMilliseconds, bodyText, captured));
        }
    }

    private async Task Record(HttpContext ctx, long durationMs, string bodyText, Exception? err)
    {
        try
        {
            var req = ctx.Request;
            var userId = (int)ctx.UserId();
            var requestUrl = Truncate(req.Path + req.QueryString, 255);
            var ua = Truncate(req.Headers["user-agent"].FirstOrDefault() ?? "", 512);
            var ip = ClientInfo.GetIp(ctx);

            // 请求参数：{ params, query, body }（对齐 NestJS），≤60000
            string requestBody = "";
            if (req.Body.CanSeek) { req.Body.Position = 0; requestBody = await new StreamReader(req.Body).ReadToEndAsync(); }
            var paramsObj = new
            {
                @params = ctx.GetRouteData().Values,
                query = req.Query.ToDictionary(k => k.Key, v => v.Value.ToString()),
                body = TryParse(requestBody),
            };
            // 写库前按字段名 denylist 脱敏，防密码/第三方密钥落 request_params（对齐 NestJS scrubSensitiveData）
            var paramsJson = Truncate(LogScrub.SerializeScrubbed(paramsObj, JsonConfig.Options), 60000);

            // 业务结果码/信息：从最终响应 body 解析 code/msg（经 ResponseWrap/异常过滤器统一壳）
            var (code, msg) = ParseResult(bodyText);

            var access = new ApiAccessLog
            {
                UserId = userId,
                RequestMethod = req.Method,
                RequestUrl = requestUrl,
                RequestParams = paramsJson,
                UserIp = ip,
                UserAgent = ua,
                Status = ctx.Response.StatusCode,
                ResultCode = code,
                ResultMsg = Truncate(msg, 512),
                Duration = (int)durationMs,
                CreateTime = TimeUtil.NowUtc,
            };

            using var scope = _sp.CreateScope();
            var svc = scope.ServiceProvider.GetRequiredService<ApiLogService>();
            await svc.AddAccessLogAsync(access);

            // 仅服务端异常写错误日志（业务 ApiException 属预期，不算错误）
            if (err != null && access.Status >= 500)
            {
                var error = new ApiErrorLog
                {
                    UserId = userId,
                    RequestMethod = req.Method,
                    RequestUrl = requestUrl,
                    RequestParams = paramsJson,
                    UserIp = ip,
                    UserAgent = ua,
                    ExceptionName = err.GetType().Name,
                    ExceptionMessage = Truncate(err.Message, 60000),
                    ExceptionStackTrace = Truncate(err.ToString(), 60000),
                    ProcessStatus = "0",
                    CreateTime = TimeUtil.NowUtc,
                };
                await svc.AddErrorLogAsync(error);
            }
        }
        catch (Exception e)
        {
            Serilog.Log.ForContext<ApiAccessLogMiddleware>().Warning(e, "API 错误日志写入失败");
        }
    }

    // 从统一响应壳 body 解析 { code, msg }；非 JSON 兜底 code=status、msg=空
    private static (int code, string msg) ParseResult(string bodyText)
    {
        if (string.IsNullOrEmpty(bodyText)) return (200, "");
        try
        {
            if (JsonNode.Parse(bodyText) is JsonObject obj)
            {
                var code = obj["code"]?.GetValue<int>() ?? 200;
                var msg = obj["msg"]?.ToString() ?? "";
                return (code, msg);
            }
        }
        catch { }
        return (200, "");
    }

    private static object? TryParse(string s)
    {
        if (string.IsNullOrWhiteSpace(s)) return null;
        try { return JsonNode.Parse(s); } catch { return s; }
    }

    private static string Truncate(string s, int max) => s.Length <= max ? s : s[..max];
}
