using Microsoft.AspNetCore.Mvc;
using MiniExcelLibs;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.System;

// 字典管理：字典类型（system/dict/type）+ 字典数据（system/dict/data）
// 权威：server/src/modules/system/dict/dict.controller.ts（@Controller('system')）
[ApiController]
[Route("system/dict")]
public sealed class DictController : ControllerBase
{
    private readonly DictService _svc;
    public DictController(DictService svc) => _svc = svc;

    // ========== 字典类型 ==========

    // 新增字典类型
    [HttpPost("type")]
    [RequiresPermissions("system:dict:add")]
    [RepeatSubmit]
    public async Task<object?> AddType([FromBody] ReqDictType req)
    {
        await _svc.AddOrUpdateTypeAsync(req, HttpContext.UserName());
        return null;
    }

    // 分页查询字典类型列表
    [HttpGet("type/list")]
    [RequiresPermissions("system:dict:query")]
    public async Task<object> TypeList([FromQuery] ReqDictTypeList req) => await _svc.TypeListAsync(req);

    // 刷新缓存
    [HttpDelete("type/refreshCache")]
    [RequiresPermissions("system:dict:remove")]
    public async Task<object?> RefreshCache()
    {
        await _svc.RefreshCacheAsync();
        return null;
    }

    // 字典类型下拉（NestJS 返回 typeList 的 rows，按 createTime 排序）
    [HttpGet("type/optionselect")]
    [RequiresPermissions("system:dict:query")]
    public async Task<object> OptionSelect()
    {
        var page = await _svc.TypeListAsync(new ReqDictTypeList());
        return new { data = page.Rows };
    }

    // 通过 id 查询字典类型
    [HttpGet("type/{typeId}")]
    [RequiresPermissions("system:dict:query")]
    public async Task<object> GetType(int typeId) => new { data = await _svc.GetTypeByIdAsync(typeId) };

    // 删除字典类型
    [HttpDelete("type/{typeIds}")]
    [RequiresPermissions("system:dict:remove")]
    public async Task<object?> DeleteType(string typeIds)
    {
        await _svc.DeleteByDictIdArrAsync(typeIds.Split(',').Select(int.Parse).ToList());
        return null;
    }

    // 编辑字典类型
    [HttpPut("type")]
    [RequiresPermissions("system:dict:edit")]
    [RepeatSubmit]
    public async Task<object?> UpdateType([FromBody] ReqDictType req)
    {
        await _svc.AddOrUpdateTypeAsync(req, HttpContext.UserName());
        return null;
    }

    // ========== 字典数据 ==========

    // 通过字典类型查询字典数据（字典项渲染全站通用，仅登录可访问，对齐 NestJS 不挂权限）
    [HttpGet("data/type/{dictType}")]
    public async Task<object> DataByType(string dictType) => new { data = await _svc.GetDictDataByDictTypeAsync(dictType) };

    // 分页查询字典数据列表
    [HttpGet("data/list")]
    [RequiresPermissions("system:dict:query")]
    public async Task<object> DataList([FromQuery] ReqDictDataList req) => await _svc.DictDataListAsync(req);

    // 新增字典数据
    [HttpPost("data")]
    [RequiresPermissions("system:dict:add")]
    [RepeatSubmit]
    public async Task<object?> AddData([FromBody] ReqDictData req)
    {
        await _svc.AddOrUpdateDictDataAsync(req, HttpContext.UserName());
        return null;
    }

    // 通过 dictCode 获取字典数据
    [HttpGet("data/{dictCode}")]
    [RequiresPermissions("system:dict:query")]
    public async Task<object> GetData(int dictCode) => new { data = await _svc.FindDictDataByIdAsync(dictCode) };

    // 编辑字典数据
    [HttpPut("data")]
    [RequiresPermissions("system:dict:edit")]
    [RepeatSubmit]
    public async Task<object?> UpdateData([FromBody] ReqDictData req)
    {
        await _svc.AddOrUpdateDictDataAsync(req, HttpContext.UserName());
        return null;
    }

    // 删除字典数据
    [HttpDelete("data/{dictDatas}")]
    [RequiresPermissions("system:dict:remove")]
    public async Task<object?> DeleteData(string dictDatas)
    {
        await _svc.DeleteDictDataByidsAsync(dictDatas.Split(',').Select(int.Parse).ToList());
        return null;
    }

    // ========== 导出 ==========

    // 导出字典类型
    [HttpPost("type/export")]
    [RequiresPermissions("system:dict:export")]
    [RepeatSubmit]
    [Keep]
    public async Task<object> ExportType([FromBody] ReqDictTypeList req)
    {
        var page = await _svc.TypeListAsync(req);
        var rows = page.Rows.Select(t => new
        {
            字典编号 = t.DictId,
            字典名称 = t.DictName,
            字典类型 = t.DictType,
            状态 = t.Status == "0" ? "正常" : "停用",
        });
        var ms = new MemoryStream();
        await ms.SaveAsAsync(rows);
        ms.Position = 0;
        return File(ms, "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "dict_type.xlsx");
    }

    // 导出字典数据
    [HttpPost("data/export")]
    [RequiresPermissions("system:dict:export")]
    [RepeatSubmit]
    [Keep]
    public async Task<object> ExportData([FromBody] ReqDictDataList req)
    {
        var page = await _svc.DictDataListAsync(req);
        var rows = page.Rows.Select(d => new
        {
            字典编码 = d.DictCode,
            字典标签 = d.DictLabel,
            字典键值 = d.DictValue,
            字典排序 = d.DictSort,
            字典类型 = d.DictType,
            状态 = d.Status == "0" ? "正常" : "停用",
        });
        var ms = new MemoryStream();
        await ms.SaveAsAsync(rows);
        ms.Position = 0;
        return File(ms, "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "dict_data.xlsx");
    }
}
