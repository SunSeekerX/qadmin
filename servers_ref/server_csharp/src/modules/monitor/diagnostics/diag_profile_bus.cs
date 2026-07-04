using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;
using StackExchange.Redis;
using QAdmin.Infrastructure.Redis;
using QAdmin.Infrastructure.Worker;

namespace QAdmin.Modules.Monitor;

// CPU 采样跨 worker 指令总线（逐字对齐 NestJS MonDiagProfileBusService）：
// 订阅 qadmin:diag:profile:cmd，目标含本 worker 时本进程采样并把结果写回 qadmin:diag:profile:result:{requestId}:{workerId}(String JSON, TTL 120s)。
// dispatch 带 worker → 发指令到总线让目标采样并轮询取回；不带 → 直接采本进程。
// 单例 + 托管服务：启动订阅、关停退订（订阅须常驻，故不能用 scoped；采样时按需建 scope 取 DiagnosticsService）。
public sealed class DiagProfileBusService : BackgroundService
{
    // 可被采样的语言（对齐 NestJS PROFILEABLE_LANGS，本端按要求含 csharp）
    private static readonly string[] ProfileableLangs = { "nestjs", "go", "rust", "csharp" };

    private readonly IConnectionMultiplexer _mux;
    private readonly WorkerRegistry _registry;
    private readonly IServiceProvider _sp;
    private readonly ILogger<DiagProfileBusService> _logger;

    public DiagProfileBusService(IConnectionMultiplexer mux, WorkerRegistry registry,
        IServiceProvider sp, ILogger<DiagProfileBusService> logger)
    {
        _mux = mux;
        _registry = registry;
        _sp = sp;
        _logger = logger;
    }

    private IDatabase Db => _mux.GetDatabase();

    protected override Task ExecuteAsync(CancellationToken stoppingToken)
    {
        var channel = RedisChannel.Literal(RedisKeys.DiagProfileCmdChannel);
        _mux.GetSubscriber().Subscribe(channel, (_, message) =>
        {
            HandleCommandAsync(message.ToString()).ContinueWith(t =>
            {
                if (t.Exception != null) _logger.LogWarning(t.Exception, "采样指令处理失败");
            });
        });
        _logger.LogInformation("CPU 采样指令总线已订阅");
        return Task.CompletedTask;
    }

    public override async Task StopAsync(CancellationToken cancellationToken)
    {
        try { await _mux.GetSubscriber().UnsubscribeAsync(RedisChannel.Literal(RedisKeys.DiagProfileCmdChannel)); }
        catch (Exception e) { _logger.LogWarning(e, "退订采样指令总线失败"); }
        await base.StopAsync(cancellationToken);
    }

    // 收到指令：仅当 targets 含本 worker 才采样，结果写回 result key（发起方轮询取回）
    private async Task HandleCommandAsync(string message)
    {
        var cmd = JsonNode.Parse(message)?.AsObject();
        if (cmd == null) return;
        var targets = cmd["targets"]?.AsArray();
        if (targets == null || !targets.Any(t => t?.ToString() == _registry.WorkerId)) return;

        var seconds = Math.Min(60, Math.Max(1, (int?)cmd["seconds"] ?? 10));
        var top = Math.Min(200, Math.Max(1, (int?)cmd["top"] ?? 30));
        var raw = (bool?)cmd["raw"] ?? false;
        var requestId = cmd["requestId"]?.ToString() ?? "";

        var result = await ProfileLocalSafeAsync(seconds, top, raw);
        try
        {
            await Db.StringSetAsync(RedisKeys.DiagProfileResult(requestId, _registry.WorkerId),
                JsonSerializer.Serialize(result), TimeSpan.FromSeconds(RedisKeyTtl.DiagProfileResult));
        }
        catch (Exception e) { _logger.LogWarning(e, "采样结果写回失败: {Msg}", e.Message); }
    }

    private async Task<object> ProfileLocalSafeAsync(int seconds, int top, bool raw)
    {
        try
        {
            using var scope = _sp.CreateScope();
            var diagnostics = scope.ServiceProvider.GetRequiredService<DiagnosticsService>();
            return await diagnostics.RunCpuProfileAsync(seconds, top, raw);
        }
        catch (Exception e)
        {
            _logger.LogWarning(e, "本地 CPU 采样失败");
            return new { workerId = _registry.WorkerId, lang = WorkerRegistry.Lang, pid = Environment.ProcessId, error = e.Message };
        }
    }

    public async Task<List<JsonObject>> ListWorkersAsync() => await _registry.ListAsync();

    // 分发采样：无目标采本进程；'all' 向全部可采 worker 广播并汇总；指定 workerId 单点采样
    public async Task<object> DispatchAsync(string? target, int seconds, int top, bool raw)
    {
        if (string.IsNullOrEmpty(target))
        {
            using var scope = _sp.CreateScope();
            return await scope.ServiceProvider.GetRequiredService<DiagnosticsService>().RunCpuProfileAsync(seconds, top, raw);
        }

        var workers = await _registry.ListAsync();
        var langOf = workers.ToDictionary(w => w["id"]?.ToString() ?? "", w => w["lang"]?.ToString() ?? "");

        if (target == "all")
        {
            var requestId = $"{_registry.WorkerId}_{NewReqSuffix()}";
            var profileable = workers.Where(w => ProfileableLangs.Contains(w["lang"]?.ToString())).ToList();
            if (profileable.Count > 0)
                await PublishCommandAsync(requestId, profileable.Select(w => w["id"]?.ToString() ?? "").ToList(), seconds, top, raw);
            var results = await Task.WhenAll(workers.Select(w =>
            {
                var id = w["id"]?.ToString() ?? "";
                var lang = w["lang"]?.ToString() ?? "";
                return ProfileableLangs.Contains(lang)
                    ? AwaitResultAsync(requestId, id, seconds)
                    : Task.FromResult<object>(new { workerId = id, lang, error = $"{lang} 暂不支持采样" });
            }));
            return new { results };
        }

        if (!langOf.TryGetValue(target, out var targetLang))
            return new { workerId = target, error = "worker 不在线" };
        if (!ProfileableLangs.Contains(targetLang))
            return new { workerId = target, lang = targetLang, error = $"{targetLang} 暂不支持采样" };

        var reqId = $"{_registry.WorkerId}_{NewReqSuffix()}";
        await PublishCommandAsync(reqId, new List<string> { target }, seconds, top, raw);
        return await AwaitResultAsync(reqId, target, seconds);
    }

    private async Task PublishCommandAsync(string requestId, List<string> targets, int seconds, int top, bool raw)
    {
        var payload = new JsonObject
        {
            ["requestId"] = requestId,
            ["targets"] = new JsonArray(targets.Select(t => (JsonNode)t!).ToArray()),
            ["seconds"] = seconds,
            ["top"] = top,
            ["raw"] = raw,
            ["wid"] = _registry.WorkerId,
        };
        await _mux.GetSubscriber().PublishAsync(RedisChannel.Literal(RedisKeys.DiagProfileCmdChannel), payload.ToJsonString());
    }

    // 轮询取回目标 worker 写入的采样结果，取到即删除；超过 采样时长+10s 仍无则判未响应
    private async Task<object> AwaitResultAsync(string requestId, string workerId, int seconds)
    {
        var key = RedisKeys.DiagProfileResult(requestId, workerId);
        var deadline = DateTimeOffset.UtcNow.AddMilliseconds(seconds * 1000 + 10_000);
        while (DateTimeOffset.UtcNow < deadline)
        {
            var json = await Db.StringGetAsync(key);
            if (!json.IsNullOrEmpty)
            {
                try { await Db.KeyDeleteAsync(key); } catch (Exception e) { _logger.LogWarning(e, "删除采样结果 key 失败"); }
                return JsonNode.Parse((string)json!) ?? new JsonObject();
            }
            await Task.Delay(250);
        }
        return new { workerId, error = "worker 未响应（可能离线、繁忙或不支持采样）" };
    }

    private static string NewReqSuffix() => Convert.ToHexString(RandomNumberGenerator.GetBytes(8)).ToLowerInvariant();
}
