using System.Text.Json;
using System.Text.Json.Nodes;
using Microsoft.AspNetCore.Mvc;
using Microsoft.AspNetCore.Mvc.Filters;
using Microsoft.AspNetCore.Mvc.Infrastructure;

namespace QAdmin.Common;

// 统一响应壳：把 controller 返回的对象摊平为 { code:200, msg:"Ok", ...payload }
// 完全对齐 NestJS AjaxResult.success(data) 的 new AjaxResult(200,'Ok',data) + Object.assign(this,data)。
// - 返回 null / void → { code, msg }
// - 返回对象 → 字段摊到顶层
// - 返回数组等非对象 → 包到 { data: ... }（controller 约定用 { data = arr } 显式包，见 getRouters）
// - 标 [Keep] 的接口（文件下载）跳过包装
public sealed class ResponseWrapFilter : IActionFilter
{
    public void OnActionExecuting(ActionExecutingContext context) { }

    public void OnActionExecuted(ActionExecutedContext context)
    {
        if (context.Exception != null) return; // 交给异常过滤器
        if (context.ActionDescriptor.EndpointMetadata.OfType<KeepAttribute>().Any()) return;

        object? payload = context.Result switch
        {
            ObjectResult o => o.Value,
            JsonResult j => j.Value,
            EmptyResult => null,
            _ => SkipSentinel.Value,
        };
        if (ReferenceEquals(payload, SkipSentinel.Value)) return; // FileResult/ContentResult 等不包

        var root = new JsonObject { ["code"] = 200, ["msg"] = "Ok" };
        if (payload != null)
        {
            var node = JsonSerializer.SerializeToNode(payload, payload.GetType(), JsonConfig.Options);
            // 分页/列表（IWrapInData）整体进 data：{code,msg,data:{rows,total}}（对齐 NestJS/Go，前端读 response.data.rows）
            if (payload is IWrapInData)
                root["data"] = node;
            else if (node is JsonObject obj)
                foreach (var kv in obj.ToList())
                {
                    obj.Remove(kv.Key);
                    root[kv.Key] = kv.Value;
                }
            else
                root["data"] = node;
        }
        context.Result = new ContentResult
        {
            Content = root.ToJsonString(JsonConfig.Options),
            ContentType = "application/json; charset=utf-8",
            StatusCode = 200,
        };
    }

    private static class SkipSentinel { public static readonly object Value = new(); }
}

// 全局异常 → { code, msg, errCode? }；ApiException 按其 HttpStatus 走（401/500→HTTP 200，403/400→HTTP=code），未捕获走 HTTP 500
// errCode 仅 bizError 抛出（ApiException.BizCode 非空）时出现，成功壳永不带（对齐 NestJS/Java 信封）
public sealed class GlobalExceptionFilter : IExceptionFilter
{
    private readonly ILogger<GlobalExceptionFilter> _logger;

    public GlobalExceptionFilter(ILogger<GlobalExceptionFilter> logger) => _logger = logger;

    public void OnException(ExceptionContext context)
    {
        int code; int httpStatus; string msg; string? bizCode = null;
        if (context.Exception is ApiException ae)
        {
            code = ae.Code;
            msg = ae.Message;
            httpStatus = ae.HttpStatus;
            bizCode = ae.BizCode;
        }
        else if (context.Exception is ClickHouseUnavailableException che)
        {
            // CH(统计/分析)不可用 → 真实 HTTP 503，不伪装成 200/空（对齐 NestJS filter）
            code = 503;
            httpStatus = 503;
            msg = che.Message;
        }
        else
        {
            code = 500;
            httpStatus = 500;
            msg = context.Exception.Message;
            _logger.LogError(context.Exception, "未处理异常 {Path}", context.HttpContext.Request.Path);
        }

        var body = new JsonObject { ["code"] = code, ["msg"] = msg };
        if (!string.IsNullOrEmpty(bizCode)) body["errCode"] = bizCode; // 语言无关语义码，仅 bizError 携带
        context.Result = new ContentResult
        {
            Content = body.ToJsonString(JsonConfig.Options),
            ContentType = "application/json; charset=utf-8",
            StatusCode = httpStatus,
        };
        context.ExceptionHandled = true;
    }
}
