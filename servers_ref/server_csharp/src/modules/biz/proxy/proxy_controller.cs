using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.Biz;

// 代理池后台。权威：server/src/modules_biz/proxy_pool/proxy_pool.controller.ts（@Controller('proxy')）。
// biz 嵌套契约：列表/详情用 { data = ... } 显式包一层，经响应壳摊平后前端读 res.data.rows / res.data。
// 增删改返回 null（响应壳出 { code, msg }）；带 message 的返回 new { message }。
// 固定路径用 {id:int} 约束让字面量段优先，对齐 NestJS「固定路径在 :id 之前」。
// 权限：biz:proxy:add/edit/remove；GET 仅需登录。SSE 端点 [Keep] 跳过响应壳 + [AllowAnonymous]（ticket 认证）。
[ApiController]
[Route("proxy")]
public sealed class ProxyController : ControllerBase
{
    private readonly ProxyService _svc;
    private readonly ProxyHealthService _health;
    private readonly ProxyStatsChService _stats;
    private readonly ProxyTlsService _tls;
    private readonly ProxyStressService _stress;

    public ProxyController(ProxyService svc, ProxyHealthService health, ProxyStatsChService stats, ProxyTlsService tls, ProxyStressService stress)
    {
        _svc = svc;
        _health = health;
        _stats = stats;
        _tls = tls;
        _stress = stress;
    }

    // 页面初始化数据
    [HttpGet("init")]
    public async Task<object> Init() => new { data = await _svc.GetInitDataAsync(_health) };

    // 路由表状态（调试）
    [HttpGet("route-stats")]
    public async Task<object> RouteStats() => new { data = await _svc.GetRouteStatsAsync() };

    // 代理列表
    [HttpGet("list")]
    public async Task<object> List([FromQuery] ReqQueryProxy query)
    {
        var (list, total) = await _svc.FindAllAsync(query);
        return new { data = new { rows = list, total } };
    }

    // 批量删除代理
    [HttpDelete("batch/{ids}")]
    [RequiresPermissions("biz:proxy:remove")]
    public async Task<object> DeleteMany(string ids)
    {
        var idArr = ids.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.DeleteManyAsync(idArr);
        return new { data = new { message = $"已删除 {idArr.Count} 个代理" } };
    }

    // 触发全部代理健康检查
    [HttpPost("health-check/all")]
    [RequiresPermissions("biz:proxy:edit")]
    public async Task<object> HealthCheckAll()
    {
        var started = await _health.TryManualCheckAllAsync();
        return new { data = new { started, message = started ? "健康检查完成" : "已有健康检查在进行中，请稍后重试" } };
    }

    // ========== 压测（固定路径，:id 之前） ==========

    [HttpPost("stress-test")]
    [RequiresPermissions("biz:proxy:edit")]
    public async Task<object> StressTestStart([FromBody] StressTestRequest body)
    {
        if (body.ProxyId <= 0) throw new ApiException("proxyId 必填", 400);
        return new { data = await _stress.StartTaskAsync(body) };
    }

    // SSE 实时进度（ticket 认证，跳过响应壳与 JWT）
    [HttpGet("stress-test/stream/{taskId}")]
    [AllowAnonymous]
    [Keep]
    public async Task StressTestStream(string taskId, [FromQuery] string? ticket)
        => await _stress.StreamSseAsync(taskId, ticket, Response);

    [HttpPost("stress-test/stop/{taskId}")]
    [RequiresPermissions("biz:proxy:edit")]
    public async Task<object> StressTestStop(string taskId)
    {
        var err = await _stress.StopTaskAsync(taskId);
        if (err != null) throw new ApiException(err, 400);
        return new { data = new { message = "已停止" } };
    }

    [HttpGet("stress-test/tasks")]
    public async Task<object> StressTestTasks() => new { data = await _stress.ListTasksAsync() };

    [HttpGet("stress-test/targets")]
    public object StressTestTargets() => new { data = _stress.GetPresetTargets() };

    // ========== 配置管理 ==========

    [HttpGet("config/health-check")]
    public async Task<object> GetHealthCheckConfig() => new { data = await _health.GetConfigAsync() };

    [HttpPut("config/health-check")]
    [RequiresPermissions("biz:proxy:edit")]
    public async Task<object> UpdateHealthCheckConfig([FromBody] ReqUpdateHealthCheckConfig dto)
        => new { data = await _health.UpdateConfigAsync(dto) };

    [HttpGet("config/transport")]
    public async Task<object> GetTransportConfig() => new { data = await _svc.GetTransportConfigAsync() };

    [HttpPut("config/transport")]
    [RequiresPermissions("biz:proxy:edit")]
    public async Task<object> UpdateTransportConfig([FromBody] ReqUpdateTransportConfig dto)
        => new { data = await _svc.UpdateTransportConfigAsync(dto) };

    // ========== 分组管理 ==========

    [HttpGet("group/list")]
    public async Task<object> ListGroups() => new { data = new { rows = await _svc.FindAllGroupsAsync() } };

    [HttpPost("group")]
    [RequiresPermissions("biz:proxy:add")]
    public async Task<object> CreateGroup([FromBody] ReqCreateProxyGroup dto)
    {
        var g = await _svc.CreateGroupAsync(dto, HttpContext.UserName());
        return new { data = new { id = g.Id, message = "创建成功" } };
    }

    [HttpPut("group/{id:int}")]
    [RequiresPermissions("biz:proxy:edit")]
    public async Task<object> UpdateGroup(int id, [FromBody] ReqUpdateProxyGroup dto)
    {
        await _svc.UpdateGroupAsync(id, dto, HttpContext.UserName());
        return new { data = new { message = "更新成功" } };
    }

    [HttpDelete("group/{id:int}")]
    [RequiresPermissions("biz:proxy:remove")]
    public async Task<object> DeleteGroup(int id)
    {
        await _svc.DeleteGroupAsync(id);
        return new { data = new { message = "删除成功" } };
    }

    [HttpPost("groups/batch")]
    public async Task<object> GetProxiesGroups([FromBody] ReqProxiesGroups dto)
        => new { data = await _svc.GetProxiesGroupIdsAsync(dto.ProxyIds) };

    // ========== ClickHouse 统计（走共享 CH HTTP 客户端，CH 不可用降级 503） ==========

    [HttpGet("stats/dashboard")]
    public async Task<object> GetDashboard([FromQuery] ProxyStatsDashboardQuery dto)
        => new { data = await _stats.QueryDashboardAsync(dto.TimeRange ?? "1h") };

    [HttpGet("stats/switch-logs")]
    public async Task<object> GetSwitchLogs([FromQuery] ProxySwitchLogQuery dto) => new { data = await _stats.QuerySwitchLogsAsync(dto) };

    // ========== TLS 指纹配置 ==========

    [HttpGet("tls-profiles/list")]
    public async Task<object> ListTlsProfiles() => new { data = new { rows = await _tls.FindAllAsync() } };

    [HttpGet("tls-profiles/{id:int}")]
    public async Task<object> GetTlsProfile(int id) => new { data = await _tls.FindByIdAsync(id) };

    [HttpPost("tls-profiles")]
    [RequiresPermissions("biz:proxy:add")]
    public async Task<object> CreateTlsProfile([FromBody] ReqCreateTlsProfile dto)
    {
        var p = await _tls.CreateAsync(dto, HttpContext.UserName());
        return new { data = new { id = p.Id, message = "创建成功" } };
    }

    [HttpPut("tls-profiles/{id:int}")]
    [RequiresPermissions("biz:proxy:edit")]
    public async Task<object> UpdateTlsProfile(int id, [FromBody] ReqUpdateTlsProfile dto)
    {
        await _tls.UpdateAsync(id, dto, HttpContext.UserName());
        return new { data = new { message = "更新成功" } };
    }

    [HttpDelete("tls-profiles/{id:int}")]
    [RequiresPermissions("biz:proxy:remove")]
    public async Task<object> DeleteTlsProfile(int id)
    {
        await _tls.RemoveAsync(id);
        return new { data = new { message = "删除成功" } };
    }

    [HttpPost("tls-profiles/test")]
    [RequiresPermissions("biz:proxy:edit")]
    public async Task<object> TestTlsProfile([FromBody] ReqTestTlsProfile dto)
        => new { data = await _tls.TestProfileAsync(dto.Host, dto.Port ?? 443, dto.ProfileId) };

    // 批量检查代理 URL
    [HttpPost("batch-check")]
    [RequiresPermissions("biz:proxy:edit")]
    public async Task<object> BatchCheckUrls([FromBody] ReqBatchCheck dto)
    {
        if (dto.Urls.Count == 0) return new { data = new { results = new List<object>(), truncated = false, total = 0, @checked = 0 } };
        var truncated = dto.Urls.Count > 100;
        var urls = dto.Urls.Take(100).ToList();
        var results = await _health.CheckProxyUrlsAsync(urls);
        return new { data = new { results, truncated, total = dto.Urls.Count, @checked = urls.Count } };
    }

    // ========== :id 参数路由（放在固定路径之后） ==========

    [HttpGet("{id:int}")]
    public async Task<object> GetById(int id) => new { data = await _svc.FindByIdAsync(id) };

    [HttpGet("{id:int}/context-stats")]
    public async Task<object> GetContextStats(int id) => new { data = await _svc.GetProxyContextStatsAsync(id) };

    [HttpPost]
    [RequiresPermissions("biz:proxy:add")]
    public async Task<object> Create([FromBody] ReqCreateProxy dto)
    {
        var p = await _svc.CreateAsync(dto, HttpContext.UserName());
        return new { data = new { id = p.Id, message = "创建成功" } };
    }

    [HttpPost("batch")]
    [RequiresPermissions("biz:proxy:add")]
    public async Task<object> CreateMany([FromBody] ReqCreateProxyBatch dto)
    {
        var result = await _svc.CreateManyAsync(dto.Items);
        return new { data = result };
    }

    [HttpPut("{id:int}")]
    [RequiresPermissions("biz:proxy:edit")]
    public async Task<object> Update(int id, [FromBody] ReqUpdateProxy dto)
    {
        await _svc.UpdateAsync(id, dto, HttpContext.UserName());
        return new { data = new { message = "更新成功" } };
    }

    [HttpDelete("{id:int}")]
    [RequiresPermissions("biz:proxy:remove")]
    public async Task<object> Delete(int id)
    {
        await _svc.DeleteAsync(id);
        return new { data = new { message = "删除成功" } };
    }

    [HttpPost("{id:int}/health-check")]
    [RequiresPermissions("biz:proxy:edit")]
    public async Task<object> HealthCheck(int id) => new { data = await _health.CheckProxyByIdAsync(id) };

    [HttpPost("{id:int}/quality-check")]
    [RequiresPermissions("biz:proxy:edit")]
    public async Task<object> QualityCheck(int id) => new { data = await _health.CheckProxyQualityAsync(id) };

    [HttpGet("{id:int}/health-history")]
    public async Task<object> GetHealthHistory(int id) => new { data = await _health.GetHealthHistoryAsync(id) };

    [HttpDelete("{id:int}/health-history")]
    [RequiresPermissions("biz:proxy:remove")]
    public async Task<object> ClearHealthHistory(int id)
    {
        await _health.ClearHealthHistoryAsync(id);
        return new { data = new { message = "已清除" } };
    }

    [HttpGet("{id:int}/groups")]
    public async Task<object> GetProxyGroups(int id) => new { data = new { groupIds = await _svc.GetProxyGroupIdsAsync(id) } };

    [HttpPut("{id:int}/groups")]
    [RequiresPermissions("biz:proxy:edit")]
    public async Task<object> SetProxyGroups(int id, [FromBody] ReqSetProxyGroups dto)
    {
        await _svc.SetProxyGroupsAsync(id, dto.GroupIds);
        return new { data = new { message = "设置成功" } };
    }

    [HttpGet("{id:int}/latency-trend")]
    public async Task<object> GetLatencyTrend(int id, [FromQuery] ProxyStatsQuery dto)
        => new { data = await _stats.QueryLatencyTrendAsync(id, dto.TimeRange ?? "1h", dto.ContextKey) };

    [HttpGet("{id:int}/context-history")]
    public async Task<object> GetContextHistory(int id, [FromQuery] ProxyStatsQuery dto)
        => new { data = await _stats.QueryContextHistoryAsync(id, dto.TimeRange ?? "1h") };
}
