using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.Tool;

// 代码生成器，逐字对齐 NestJS gen.controller.ts（@Controller('tool/gen')）
[ApiController]
[Route("tool/gen")]
public sealed class GenController : ControllerBase
{
    private readonly GenService _svc;
    public GenController(GenService svc) => _svc = svc;

    // 已导入的生成表分页
    [HttpGet("list")]
    [RequiresPermissions("tool:gen:list")]
    public async Task<object> List([FromQuery] ReqGenTableList dto) => await _svc.ListAsync(dto);

    // 数据库待导入表分页
    [HttpGet("db/list")]
    [RequiresPermissions("tool:gen:list")]
    public async Task<object> DbList([FromQuery] ReqDbTableList dto) => await _svc.ListDbTablesAsync(dto);

    // 预览生成代码：返回 { data: { 路径: 源码 } }
    [HttpGet("preview/{tableId:long}")]
    [RequiresPermissions("tool:gen:preview")]
    public async Task<object> Preview(long tableId) => new { data = await _svc.PreviewAsync(tableId) };

    // 生成代码到磁盘：返回 { data: { path } }
    [HttpGet("genCode/{tableName}")]
    [RequiresPermissions("tool:gen:code")]
    [Log("代码生成", BusinessType.Other)]
    public async Task<object> GenCode(string tableName)
    {
        var path = await _svc.GenCodeAsync(tableName);
        return new { data = new { path } };
    }

    // 同步数据库结构
    [HttpGet("synchDb/{tableName}")]
    [RequiresPermissions("tool:gen:edit")]
    public async Task<object?> SynchDb(string tableName) { await _svc.SynchDbAsync(tableName); return null; }

    // 批量生成代码打包 zip 下载（tables=a,b 查询参数），静态路由须在 {tableId:long} 之前
    [HttpGet("batchGenCode")]
    [Keep]
    [RequiresPermissions("tool:gen:code")]
    [Log("代码生成", BusinessType.Other)]
    public async Task<IActionResult> BatchGenCode([FromQuery] string? tables)
    {
        var names = (tables ?? "").Split(',', StringSplitOptions.RemoveEmptyEntries).ToList();
        var zip = await _svc.BatchGenCodeAsync(names);
        return File(zip, "application/zip", "qadmin.zip");
    }

    // 表 + 字段详情（editTable 用：res.data = { info, rows, tables }）
    [HttpGet("{tableId:long}")]
    [RequiresPermissions("tool:gen:query")]
    public async Task<object> GetInfo(long tableId)
    {
        var table = await _svc.GetInfoAsync(tableId);
        var rows = table.Columns ?? new List<QAdmin.Entities.GenTableColumn>();
        return new { data = new { info = table, rows, tables = Array.Empty<object>() } };
    }

    // 导入表（tables=a,b 查询参数）
    [HttpPost("importTable")]
    [RequiresPermissions("tool:gen:import")]
    [Log("代码生成", BusinessType.Import)]
    public async Task<object?> ImportTable([FromQuery] string? tables)
    {
        var names = (tables ?? "").Split(',', StringSplitOptions.RemoveEmptyEntries).ToList();
        await _svc.ImportTablesAsync(names);
        return null;
    }

    // 修改生成配置
    [HttpPut("")]
    [RequiresPermissions("tool:gen:edit")]
    [Log("代码生成", BusinessType.Update)]
    public async Task<object?> Update([FromBody] UpdateGenTable dto) { await _svc.UpdateAsync(dto); return null; }

    // 删除生成配置（tableIds=a,b）
    [HttpDelete("{tableIds}")]
    [RequiresPermissions("tool:gen:remove")]
    [Log("代码生成", BusinessType.Delete)]
    public async Task<object?> Delete(string tableIds)
    {
        var ids = tableIds.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(long.Parse).ToList();
        await _svc.DeleteAsync(ids);
        return null;
    }
}
