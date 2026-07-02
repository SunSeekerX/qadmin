using System.Text.Json;
using SqlSugar;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Infrastructure.Redis;

namespace QAdmin.Modules.System;

// 字典类型 + 字典数据。权威：NestJS dict.service.ts。
public sealed class DictService
{
    private readonly ISqlSugarClient _db;
    private readonly IConnectionMultiplexer _mux;

    public DictService(ISqlSugarClient db, IConnectionMultiplexer mux)
    {
        _db = db;
        _mux = mux;
    }

    private IDatabase Redis => _mux.GetDatabase();

    // ========== 字典类型 ==========

    // 分页查询字典类型（dictName/dictType 模糊，status 精确，create_time 区间，order createTime ASC）
    public async Task<PageResult<SysDictType>> TypeListAsync(ReqDictTypeList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<SysDictType>()
            .WhereIF(!string.IsNullOrEmpty(req.DictName), t => t.DictName.Contains(req.DictName!))
            .WhereIF(!string.IsNullOrEmpty(req.DictType), t => t.DictType.Contains(req.DictType!))
            .WhereIF(!string.IsNullOrEmpty(req.Status), t => t.Status == req.Status)
            .WhereIF(!string.IsNullOrEmpty(req.BeginTime), t => t.CreateTime >= TimeUtil.ParseBizTimeToUtc(req.BeginTime!))
            .WhereIF(!string.IsNullOrEmpty(req.EndTime), t => t.CreateTime <= TimeUtil.BizDateNextDayUtc(req.EndTime!))
            .OrderBy(t => t.CreateTime)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<SysDictType>(rows, total);
    }

    public async Task<SysDictType?> GetTypeByIdAsync(int dictId) =>
        await _db.Queryable<SysDictType>().InSingleAsync(dictId);

    // 新增/编辑字典类型（按 dictType 查重，排除自身；重复抛错）
    public async Task AddOrUpdateTypeAsync(ReqDictType req, string operatorName)
    {
        var dup = await _db.Queryable<SysDictType>()
            .WhereIF(req.DictId > 0, t => t.DictId != req.DictId)
            .AnyAsync(t => t.DictType == req.DictType);
        if (dup) throw new ApiException("该字典类型已存在，请更换");

        var now = TimeUtil.NowUtc;
        if (req.DictId > 0)
        {
            await _db.Updateable<SysDictType>()
                .SetColumns(t => new SysDictType
                {
                    DictName = req.DictName,
                    DictType = req.DictType,
                    Status = req.Status,
                    Remark = req.Remark,
                    UpdateBy = operatorName,
                    UpdateTime = now,
                })
                .Where(t => t.DictId == req.DictId)
                .ExecuteCommandAsync();
        }
        else
        {
            var entity = new SysDictType
            {
                DictName = req.DictName,
                DictType = req.DictType,
                Status = req.Status,
                Remark = req.Remark,
                CreateBy = operatorName,
                UpdateBy = operatorName,
                CreateTime = now,
                UpdateTime = now,
            };
            await _db.Insertable(entity).ExecuteCommandAsync();
        }
    }

    // 删除字典类型（类型下存在字典数据则拒绝，错误文案按字典编号）
    public async Task DeleteByDictIdArrAsync(List<int> dictIdArr)
    {
        if (dictIdArr.Count == 0) return;
        var errorIds = new List<int>();
        foreach (var dictId in dictIdArr)
        {
            var hasData = await _db.Queryable<SysDictData>().Where(d => d.DictTypeId == dictId).AnyAsync();
            if (hasData) errorIds.Add(dictId);
        }
        if (errorIds.Count > 0)
            throw new ApiException($"字典编号为{string.Join("、", errorIds)}的字典存在字典值，请先删除字典值");
        await _db.Deleteable<SysDictType>().Where(t => dictIdArr.Contains(t.DictId)).ExecuteCommandAsync();
    }

    // 清除缓存：scan 删除 qadmin:sys:dict:*（对齐 NestJS refreshCache）
    public async Task RefreshCacheAsync()
    {
        var server = _mux.GetServer(_mux.GetEndPoints()[0]);
        await foreach (var key in server.KeysAsync(pattern: RedisKeys.SysDict("*")))
            await Redis.KeyDeleteAsync(key);
    }

    // ========== 字典数据 ==========

    // 通过 dictType 获取字典数据（排除停用，order dict_sort）并缓存到 redis qadmin:sys:dict:<type>
    public async Task<List<SysDictData>> GetDictDataByDictTypeAsync(string dictType)
    {
        var key = RedisKeys.SysDict(dictType);
        var cached = await Redis.StringGetAsync(key);
        if (!cached.IsNull)
            return JsonSerializer.Deserialize<List<SysDictData>>((string)cached!) ?? new();

        var rows = await _db.Ado.SqlQueryAsync<SysDictData>(
            "SELECT d.dict_data AS DictCode, d.dict_sort AS DictSort, d.dict_label AS DictLabel, d.dict_value AS DictValue, " +
            "d.css_class AS CssClass, d.list_class AS ListClass, d.is_default AS IsDefault, d.status AS Status, " +
            "d.dict_type_dict_id AS DictTypeId, d.create_time AS CreateTime, d.update_time AS UpdateTime, " +
            "d.create_by AS CreateBy, d.update_by AS UpdateBy, d.remark AS Remark " +
            "FROM sys_dict_data d INNER JOIN sys_dict_type t ON t.dict_id = d.dict_type_dict_id AND t.status = '0' " +
            "WHERE t.dict_type = @dt AND d.status = '0' ORDER BY d.dict_sort",
            new List<SugarParameter> { new("@dt", dictType) });
        await Redis.StringSetAsync(key, JsonSerializer.Serialize(rows));
        return rows;
    }

    // 分页查询字典数据（按 dictType JOIN，回填 dictType 字符串；status 精确，dictLabel 模糊）
    public async Task<PageResult<SysDictData>> DictDataListAsync(ReqDictDataList req)
    {
        var where = " WHERE 1=1 ";
        var pars = new List<SugarParameter>();
        if (!string.IsNullOrEmpty(req.Status)) { where += " AND d.status = @st "; pars.Add(new("@st", req.Status)); }
        if (!string.IsNullOrEmpty(req.DictLabel)) { where += " AND d.dict_label LIKE @dl "; pars.Add(new("@dl", "%" + req.DictLabel + "%")); }

        // NestJS 用 innerJoin dictType.dictType = :dictType（dictType 总带）
        var from = " FROM sys_dict_data d INNER JOIN sys_dict_type t ON t.dict_id = d.dict_type_dict_id AND t.dict_type = @dt ";
        pars.Add(new("@dt", req.DictType));

        var total = Convert.ToInt64(await _db.Ado.GetScalarAsync($"SELECT COUNT(*){from}{where}", pars));
        var rows = await _db.Ado.SqlQueryAsync<SysDictData>(
            $"SELECT d.dict_data AS DictCode, d.dict_sort AS DictSort, d.dict_label AS DictLabel, d.dict_value AS DictValue, " +
            $"d.css_class AS CssClass, d.list_class AS ListClass, d.is_default AS IsDefault, d.status AS Status, " +
            $"d.dict_type_dict_id AS DictTypeId, d.create_time AS CreateTime, d.update_time AS UpdateTime, " +
            $"d.create_by AS CreateBy, d.update_by AS UpdateBy, d.remark AS Remark, t.dict_type AS DictType" +
            $"{from}{where} ORDER BY d.dict_sort ASC, d.create_time ASC LIMIT {req.Offset},{req.Limit}", pars);
        return new PageResult<SysDictData>(rows, total);
    }

    // 新增/编辑字典数据（前端传 dictType 字符串解析为 FK；同 dictType 下 dictValue 查重，排除自身）
    public async Task AddOrUpdateDictDataAsync(ReqDictData req, string operatorName)
    {
        var dup = await GetDictDataByTypeOrValueAsync(req.DictType, req.DictValue, req.DictCode);
        if (dup) throw new ApiException("该数据键值已存在，请更换");

        // NestJS findByDictType 找不到时 FK 为 undefined（写入 null），不抛错
        var typeId = await _db.Queryable<SysDictType>()
            .Where(t => t.DictType == req.DictType)
            .Select(t => (int?)t.DictId)
            .FirstAsync();

        var now = TimeUtil.NowUtc;
        if (req.DictCode > 0)
        {
            await _db.Updateable<SysDictData>()
                .SetColumns(d => new SysDictData
                {
                    DictSort = req.DictSort,
                    DictLabel = req.DictLabel,
                    DictValue = req.DictValue,
                    DictTypeId = typeId,
                    CssClass = req.CssClass,
                    ListClass = req.ListClass,
                    IsDefault = req.IsDefault,
                    Status = req.Status,
                    Remark = req.Remark,
                    UpdateBy = operatorName,
                    UpdateTime = now,
                })
                .Where(d => d.DictCode == req.DictCode)
                .ExecuteCommandAsync();
        }
        else
        {
            var entity = new SysDictData
            {
                DictSort = req.DictSort,
                DictLabel = req.DictLabel,
                DictValue = req.DictValue,
                DictTypeId = typeId,
                CssClass = req.CssClass,
                ListClass = req.ListClass,
                IsDefault = req.IsDefault,
                Status = req.Status,
                Remark = req.Remark,
                CreateBy = operatorName,
                UpdateBy = operatorName,
                CreateTime = now,
                UpdateTime = now,
            };
            // DictType 是 IsIgnore 列，Insertable 自动跳过
            await _db.Insertable(entity).ExecuteCommandAsync();
        }
    }

    // 通过 dictCode 获取字典数据（回填 dictType 字符串）
    public async Task<SysDictData?> FindDictDataByIdAsync(int dictCode)
    {
        var data = await _db.Queryable<SysDictData>().InSingleAsync(dictCode);
        if (data == null) return null;
        if (data.DictTypeId is int typeId)
        {
            var type = await GetTypeByIdAsync(typeId);
            data.DictType = type?.DictType;
        }
        return data;
    }

    public async Task DeleteDictDataByidsAsync(List<int> dictDataArr)
    {
        if (dictDataArr.Count == 0) return;
        await _db.Deleteable<SysDictData>().Where(d => dictDataArr.Contains(d.DictCode)).ExecuteCommandAsync();
    }

    // 通过字典类型和数据键值查询数据（存在则键值重复，排除自身 dictCode）
    private async Task<bool> GetDictDataByTypeOrValueAsync(string dictType, string dictValue, int dictCode)
    {
        var from = " FROM sys_dict_data d INNER JOIN sys_dict_type t ON t.dict_id = d.dict_type_dict_id AND t.dict_type = @dt ";
        var where = " WHERE d.dict_value = @dv ";
        var pars = new List<SugarParameter> { new("@dt", dictType), new("@dv", dictValue) };
        if (dictCode > 0) { where += " AND d.dict_data <> @dc "; pars.Add(new("@dc", dictCode)); }
        var cnt = Convert.ToInt64(await _db.Ado.GetScalarAsync($"SELECT COUNT(*){from}{where}", pars));
        return cnt > 0;
    }
}
