using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;

namespace QAdmin.Modules.Infra;

// 时间范围（对齐 NestJS ParamsDto，前端发 params[beginTime]/params[endTime]）
public sealed class ParamsQuery
{
    public string? BeginTime { get; set; }
    public string? EndTime { get; set; }
}

// 分页查询访问日志：requestUrl(LIKE) + userId(等值) + create_time 时间段(params)
public sealed class ReqApiAccessLogList : PageQuery
{
    public string? RequestUrl { get; set; }
    public int? UserId { get; set; }

    [FromQuery(Name = "params")]
    public ParamsQuery? Params { get; set; }
}

// 分页查询错误日志：requestUrl(LIKE) + processStatus(等值)
public sealed class ReqApiErrorLogList : PageQuery
{
    public string? RequestUrl { get; set; }
    public string? ProcessStatus { get; set; }
}
