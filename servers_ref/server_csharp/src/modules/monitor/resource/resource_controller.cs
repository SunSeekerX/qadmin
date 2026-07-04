using System.Text.Json.Nodes;
using Microsoft.AspNetCore.Mvc;
using SqlSugar;
using StackExchange.Redis;
using QAdmin.Entities;
using QAdmin.Infrastructure.Redis;
using QAdmin.Middleware;
using QAdmin.Modules.System;

namespace QAdmin.Modules.Monitor;

// 资源监控（只读）：表大小、Redis 内存。最新快照/趋势/历史均源自 ResourceCollectorService 落盘的 sys_table_size_snapshot + qadmin:sys:mem_snapshot。
[ApiController]
[Route("monitor/resource")]
public sealed class ResourceController : ControllerBase
{
    private readonly ISqlSugarClient _db;
    private readonly IConnectionMultiplexer _mux;

    public ResourceController(ISqlSugarClient db, IConnectionMultiplexer mux)
    {
        _db = db; _mux = mux;
    }

    // 最新一批表大小快照（对齐 NestJS getLatestTableSizes）：取 MAX(snapshot_at) 那一批，dataSizeMb 降序。
    // 与 trend/history 同源于 sys_table_size_snapshot，保证列表与趋势处于同一采样时刻（资源监控采样面板语义，非实时表状态）。
    [HttpGet("table-sizes")]
    [RequiresPermissions("monitor:resource:list")]
    public async Task<object> TableSizes()
    {
        var maxAt = await _db.Queryable<SysTableSizeSnapshot>().MaxAsync(s => (DateTime?)s.SnapshotAt);
        if (maxAt == null) return new { data = Array.Empty<object>() };
        var list = await _db.Queryable<SysTableSizeSnapshot>()
            .Where(s => s.SnapshotAt == maxAt.Value)
            .OrderBy(s => s.DataSizeMb, OrderByType.Desc)
            .ToListAsync();
        return new { data = list };
    }

    // 指定表的大小趋势：读 sys_table_size_snapshot，按 days（默认 7）截断，snapshot_at 升序
    // tableName 必填非空、days 传了须 >=1（对齐 NestJS MonTableSizeTrendDto @IsNotEmpty / @IsOptional @Min(1)）：
    // 非法即抛 VALIDATION_FAILED（HTTP 400 + errCode），不静默钳制吃掉调用方参数错误；未传 days 用默认 7
    [HttpGet("table-sizes/trend")]
    [RequiresPermissions("monitor:resource:list")]
    public async Task<object> TableSizesTrend([FromQuery] string? tableName, [FromQuery] int? days)
    {
        if (string.IsNullOrEmpty(tableName)) throw BizErrors.ValidationError("isNotEmpty", "tableName");
        if (days is < 1) throw BizErrors.ValidationError("min", "days");
        var cutoff = DateTime.UtcNow.AddDays(-(days ?? 7));
        var list = await _db.Queryable<SysTableSizeSnapshot>()
            .Where(s => s.TableName == tableName && s.SnapshotAt > cutoff)
            .OrderBy(s => s.SnapshotAt, OrderByType.Asc)
            .ToListAsync();
        return new { data = list };
    }

    // 最新一条 Redis 内存快照（对齐 NestJS getLatestRedisMemory）：读 qadmin:sys:mem_snapshot 列表头(LINDEX 0)，
    // 返回采集器写入的完整快照（snapshotAt/totalKeys/usedMemory/usedMemoryHuman/sampledKeys/topKeys/prefixStats），无快照返 null。
    // 前端资源页 Redis 视图直接读 sampledKeys/snapshotAt/topKeys/prefixStats，故不能返回实时汇总（会缺这些字段）。
    // Redis 反序列化是系统边界：脏数据 catch 后按"无快照"处理，不让单条坏快照把整个接口打成 500（对齐 history 逐条容错）。
    [HttpGet("redis-memory")]
    [RequiresPermissions("monitor:resource:list")]
    public async Task<object?> RedisMemory()
    {
        var db = _mux.GetDatabase();
        var raw = await db.ListGetByIndexAsync(RedisKeys.RedisMemSnapshot, 0);
        if (raw.IsNull) return null;
        JsonNode? node;
        try { node = JsonNode.Parse((string)raw!); }
        catch (Exception e) { Serilog.Log.ForContext<ResourceController>().Warning(e, "Redis 快照解析失败"); return null; }
        if (node == null) return null;
        return new { data = node };
    }

    // Redis 内存历史：读 qadmin:sys:mem_snapshot 列表前 limit（默认 24）条，仅返回汇总
    // 不含 topKeys/prefixStats 详情（对齐 NestJS getRedisMemoryHistory）；limit 传了须 >=1（对齐 NestJS @IsOptional @Min(1)）：
    // 非法即抛 VALIDATION_FAILED，不静默钳制；未传用默认 24
    [HttpGet("redis-memory/history")]
    [RequiresPermissions("monitor:resource:list")]
    public async Task<object> RedisMemoryHistory([FromQuery] int? limit)
    {
        if (limit is < 1) throw BizErrors.ValidationError("min", "limit");
        var count = limit ?? 24;
        var db = _mux.GetDatabase();
        var raws = await db.ListRangeAsync(RedisKeys.RedisMemSnapshot, 0, count - 1);
        var result = new List<object>();
        foreach (var raw in raws)
        {
            if (raw.IsNull) continue;
            JsonNode? node;
            try { node = JsonNode.Parse((string)raw!); }
            catch (Exception e) { Serilog.Log.ForContext<ResourceController>().Warning(e, "Redis 快照解析失败"); continue; } // Redis 边界：坏快照跳过，不打挂整接口
            if (node == null) continue;
            result.Add(new
            {
                snapshotAt = (string?)node["snapshotAt"],
                totalKeys = (long?)node["totalKeys"],
                usedMemory = (long?)node["usedMemory"],
                usedMemoryHuman = (string?)node["usedMemoryHuman"],
                sampledKeys = (long?)node["sampledKeys"],
            });
        }
        return new { data = result };
    }
}
