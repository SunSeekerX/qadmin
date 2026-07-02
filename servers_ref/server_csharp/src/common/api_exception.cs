namespace QAdmin.Common;

// 业务异常，语义对齐 NestJS ApiException(msg, errCode, bizCode) / Java ApiException：
// - new ApiException(msg)                 → HTTP 200, body code=500, bizCode=null（业务失败默认；msg 为已渲染人话）
// - new ApiException(msg, 401)            → HTTP 200, body code=401（会话/权限），bizCode=null
// - new ApiException(msg, 403 或 400)     → HTTP=code, body code=code（按 HTTP 语义），bizCode=null
// - new ApiException(msg, code, bizCode)  → 同上 status 规则 + 携带对外语义码 bizCode（序列化到信封 errCode）
// msg 一律当作「已渲染好的人话」（业务异常由 BizErrors.BizError 抛出时按当前请求 locale 渲染）。
// 前端按 body.code 判定（code!=200 即失败）。
public sealed class ApiException : Exception
{
    // 信封 body.code（前端判成功/重登开关：200/401/500/403/400，语义不可改）
    public int Code { get; }
    // HTTP 响应状态码：401/500 → HTTP 200（业务码在 body）；403/400 → HTTP=code（按 HTTP 语义）
    public int HttpStatus { get; }
    // 对外语义错误码（语言无关，序列化到信封 errCode 字段；null=无语义码，不填该字段）
    public string? BizCode { get; }

    public ApiException(string message, int code = 500, string? bizCode = null) : base(message)
    {
        Code = code;
        HttpStatus = code is 401 or 500 ? 200 : code;
        BizCode = bizCode;
    }
}

// ClickHouse(统计/分析)不可用：查询失败/超时/未就绪抛出。非 ApiException，由 GlobalExceptionFilter 映射真实 HTTP 503，
// 让监控/上游代理按状态码识别失败，不伪装成 HTTP 200/空/0（对齐 NestJS ClickHouseUnavailableException）。
public sealed class ClickHouseUnavailableException : Exception
{
    public ClickHouseUnavailableException(string message = "统计数据暂不可用，请稍后重试") : base(message) { }
}

// 标记接口返回原始结果，跳过统一响应壳包装（文件下载等）
[AttributeUsage(AttributeTargets.Method)]
public sealed class KeepAttribute : Attribute { }

// 操作日志业务类型（对齐 NestJS decorators.BusinessTypeEnum，存 oper_log.business_type）
public static class BusinessType
{
    public const string Other = "0";
    public const string Insert = "2";
    public const string Update = "3";
    public const string Delete = "4";
    public const string Grant = "5";
    public const string Export = "6";
    public const string Import = "7";
    public const string Force = "8";
    public const string Clean = "9";
}
