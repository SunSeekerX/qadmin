using MiniExcelLibs;
using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.System;

[ApiController]
[Route("system/config")]
public sealed class ConfigController : ControllerBase
{
    private readonly ConfigService _svc;
    public ConfigController(ConfigService svc) => _svc = svc;

    // 分页查询参数列表
    [HttpGet("list")]
    [RequiresPermissions("system:config:query")]
    public async Task<object?> List([FromQuery] ReqConfigList req)
        => await _svc.ListAsync(req);

    // 通过 configKey 查询参数值（缓存懒加载，找不到返回空串）；对齐 NestJS 返回 { data: 值 }
    // 无前端直接调用方，挂 config:query 防任意账号按 key 读配置(如 mon_diag_api_key)
    [HttpGet("configKey/{configKey}")]
    [RequiresPermissions("system:config:query")]
    public async Task<object?> OneByConfigKey(string configKey)
        => new { data = await _svc.LazyFindByConfigKeyAsync(configKey) };

    // 清除参数缓存
    [HttpDelete("refreshCache")]
    [Log("参数设置", BusinessType.Clean)]
    public async Task<object?> RefreshCache()
    {
        await _svc.RefreshCacheAsync();
        return null;
    }

    // 通过 id 查询参数
    [HttpGet("{configId}")]
    [RequiresPermissions("system:config:query")]
    public async Task<object?> One(int configId)
        => new { data = await _svc.GetByIdAsync(configId) };

    // 新增参数
    [HttpPost("")]
    [RequiresPermissions("system:config:add")]
    [RepeatSubmit]
    [Log("参数设置", BusinessType.Insert)]
    public async Task<object?> Add([FromBody] ReqSaveConfig req)
    {
        await _svc.AddOrUpdateAsync(req, HttpContext.UserName());
        return null;
    }

    // 修改参数
    [HttpPut("")]
    [RequiresPermissions("system:config:edit")]
    [RepeatSubmit]
    [Log("参数设置", BusinessType.Update)]
    public async Task<object?> Update([FromBody] ReqSaveConfig req)
    {
        await _svc.AddOrUpdateAsync(req, HttpContext.UserName());
        return null;
    }

    // 删除参数（硬删，逗号分隔 id）
    [HttpDelete("{configIds}")]
    [RequiresPermissions("system:config:remove")]
    [Log("参数设置", BusinessType.Delete)]
    public async Task<object?> Delete(string configIds)
    {
        var ids = configIds.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.DeleteAsync(ids);
        return null;
    }

    // 导出参数列表（列=实体字段，简单实现）
    [HttpPost("export")]
    [RequiresPermissions("system:config:export")]
    [RepeatSubmit]
    [Log("参数设置", BusinessType.Export)]
    [Keep]
    public async Task<object?> Export([FromBody] ReqConfigList req)
    {
        var page = await _svc.ListAsync(req);
        var stream = new MemoryStream();
        await stream.SaveAsAsync(page.Rows, sheetName: "表格1");
        return new FileContentResult(stream.ToArray(), "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet")
        {
            FileDownloadName = "config.xlsx",
        };
    }
}
