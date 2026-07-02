using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.System;

// 敏感词（对齐 NestJS SensitiveWordController，路由 system/sensitive-word）
[ApiController]
[Route("system/sensitive-word")]
public sealed class SensitiveWordController : ControllerBase
{
    private readonly SensitiveWordService _svc;
    public SensitiveWordController(SensitiveWordService svc) => _svc = svc;

    // 分页查询敏感词
    [HttpGet("list")]
    [RequiresPermissions("system:sensitive-word:query")]
    public async Task<object> List([FromQuery] ReqSensitiveWordList req) => await _svc.ListAsync(req);

    // 检测文本是否含敏感词（NestJS 此接口无权限码）
    [HttpPost("test")]
    public async Task<object> Test([FromBody] ReqSensitiveTest req)
    {
        var words = await _svc.ValidateAsync(req.Text);
        var replaced = await _svc.ReplaceAsync(req.Text);
        return new { data = new { valid = words.Count == 0, words, replaced } };
    }

    // 敏感词详情
    [HttpGet("{id}")]
    [RequiresPermissions("system:sensitive-word:query")]
    public async Task<object> One(int id) => new { data = await _svc.FindByIdAsync(id) };

    // 新增敏感词
    [HttpPost("")]
    [RequiresPermissions("system:sensitive-word:add")]
    [Log("敏感词", BusinessType.Insert)]
    public async Task<object?> Add([FromBody] ReqAddSensitiveWord req)
    {
        await _svc.AddAsync(req);
        return null;
    }

    // 编辑敏感词
    [HttpPut("")]
    [RequiresPermissions("system:sensitive-word:edit")]
    [Log("敏感词", BusinessType.Update)]
    public async Task<object?> Update([FromBody] ReqUpdateSensitiveWord req)
    {
        await _svc.UpdateAsync(req);
        return null;
    }

    // 删除敏感词（逗号分隔 id）
    [HttpDelete("{ids}")]
    [RequiresPermissions("system:sensitive-word:remove")]
    [Log("敏感词", BusinessType.Delete)]
    public async Task<object?> Delete(string ids)
    {
        var idList = ids.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.DeleteAsync(idList);
        return null;
    }
}
