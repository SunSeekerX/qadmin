using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.Infra;

// API 日志（访问日志 / 错误日志），对齐 NestJS ApiLogController @Controller('infra/api-log')
[ApiController]
[Route("infra/api-log")]
public sealed class ApiLogController : ControllerBase
{
    private readonly ApiLogService _svc;
    public ApiLogController(ApiLogService svc) => _svc = svc;

    // 分页查询访问日志
    [HttpGet("access/list")]
    [RequiresPermissions("infra:api-access-log:query")]
    public async Task<object?> AccessList([FromQuery] ReqApiAccessLogList req) => await _svc.AccessListAsync(req);

    // 分页查询错误日志
    [HttpGet("error/list")]
    [RequiresPermissions("infra:api-error-log:query")]
    public async Task<object?> ErrorList([FromQuery] ReqApiErrorLogList req) => await _svc.ErrorListAsync(req);

    // 更新错误日志处理状态（1已处理 2已忽略）
    [HttpPut("error/{id}/process")]
    [RequiresPermissions("infra:api-error-log:edit")]
    [Log("API错误日志", BusinessType.Update)]
    public async Task<object?> Process(int id, [FromQuery] string status)
    {
        await _svc.UpdateErrorProcessAsync(id, status);
        return null;
    }

    // 清空访问日志
    [HttpDelete("access/clean")]
    [RequiresPermissions("infra:api-access-log:remove")]
    [Log("API访问日志", BusinessType.Clean)]
    public async Task<object?> Clean()
    {
        await _svc.CleanAccessAsync();
        return null;
    }
}
