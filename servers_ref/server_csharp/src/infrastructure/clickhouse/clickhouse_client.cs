using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using QAdmin.Common;
using QAdmin.Config;

namespace QAdmin.Infrastructure.ClickHouse;

// ClickHouse 共享客户端（HTTP 接口 8123，零 native 依赖，对齐 NestJS shared/clickhouse.service.ts）。
// 走 HTTP POST + FORMAT JSONEachRow 拿 JSON，避免引 ClickHouse.Client 等 native 包。
// CH 弱依赖化：启动探活失败不阻塞启动（CH 仅分析库，随时可丢，禁止业务依赖），后台 30s 重试探活直到成功；
// 未就绪期间 query/command 快速抛 ClickHouseUnavailableException（与运行中 CH 故障同一错误形态，filter 映射 503）；
// 运行中瞬时失败不回翻 available（HTTP 每请求独立，CH 恢复后自动通，已有 8s 读超时降级）。
public sealed class ClickHouseClient : BackgroundService
{
    private readonly AppConfig _cfg;
    private readonly IHttpClientFactory _httpFactory;
    private readonly ILogger<ClickHouseClient> _logger;

    // 统计读查询超时：CH 仅用于分析(可丢)，故障/过载时快速失败降级，不被拖垮请求
    private static readonly TimeSpan ReadTimeout = TimeSpan.FromMilliseconds(8000);
    // 探活超时：启动期/后台重试都用 5s 快速判定，不让 CH 故障拖慢启动
    private static readonly TimeSpan ProbeTimeout = TimeSpan.FromMilliseconds(5000);

    private volatile bool _available;

    public ClickHouseClient(AppConfig cfg, IHttpClientFactory httpFactory, ILogger<ClickHouseClient> logger)
    {
        _cfg = cfg;
        _httpFactory = httpFactory;
        _logger = logger;
    }

    public bool Available => _available;
    public string Database => _cfg.ClickHouse.Database;

    // 后台探活循环：启动探一次，未就绪则每 30s 重试，单向 未就绪→就绪 翻转
    protected override async Task ExecuteAsync(CancellationToken stoppingToken)
    {
        await ProbeAsync();
        if (_available) return;
        _logger.LogWarning("ClickHouse 暂不可用, 服务继续启动, 后台 30s 间隔重试探活");
        while (!stoppingToken.IsCancellationRequested)
        {
            try { await Task.Delay(TimeSpan.FromSeconds(30), stoppingToken); }
            catch (TaskCanceledException) { break; }
            await ProbeAsync();
            if (_available) break;
        }
    }

    // 探活：SELECT 1 成功即置 available
    private async Task ProbeAsync()
    {
        try
        {
            using var cts = new CancellationTokenSource(ProbeTimeout);
            await PostAsync("SELECT 1", withDatabase: false, cts.Token);
            _available = true;
            _logger.LogInformation("ClickHouse 连接成功");
        }
        catch (Exception e)
        {
            Console.Error.WriteLine(e);
            _logger.LogError(e, "ClickHouse 探活失败");
        }
    }

    // 查询，返回 JSONEachRow 解析后的行（每行一个 JsonObject）。
    // CH 仅用于统计分析：未就绪/失败/超时(8s)统一记堆栈并抛 ClickHouseUnavailableException，由 filter 映射 HTTP 503。
    public async Task<List<JsonObject>> QueryAsync(string sql, IReadOnlyDictionary<string, object?>? parameters = null)
    {
        if (!_available) throw new ClickHouseUnavailableException();
        try
        {
            using var cts = new CancellationTokenSource(ReadTimeout);
            var body = await PostAsync(sql + " FORMAT JSONEachRow", withDatabase: true, cts.Token, parameters);
            return ParseJsonEachRow(body);
        }
        catch (ClickHouseUnavailableException) { throw; }
        catch (Exception e)
        {
            Console.Error.WriteLine(e);
            _logger.LogError(e, "ClickHouse 查询失败: {Sql}", sql.Length > 200 ? sql[..200] : sql);
            throw new ClickHouseUnavailableException();
        }
    }

    // 执行 DDL / 无返回值的命令。未就绪抛 unavailable；执行错误原样抛出（携带 CH 返回的错误文本，供 executeDdl 逐条记录）
    public async Task CommandAsync(string sql)
    {
        if (!_available) throw new ClickHouseUnavailableException();
        await PostAsync(sql, withDatabase: true, CancellationToken.None);
    }

    // 批量写入：每行序列化为 JSONEachRow（换行分隔），POST 到 INSERT INTO table FORMAT JSONEachRow。
    // CH 仅用于统计分析：未就绪/失败统一抛 ClickHouseUnavailableException（由调用方 flush 回填，不丢不崩）。
    // 行字段名按各列名手填（camelCase 序列化会改名，故传入的 dict key 即列名，原样序列化）。
    public async Task InsertAsync(string table, IReadOnlyList<IReadOnlyDictionary<string, object?>> rows)
    {
        if (rows.Count == 0) return;
        if (!_available) throw new ClickHouseUnavailableException();
        try
        {
            var sb = new StringBuilder();
            sb.Append("INSERT INTO ").Append(table).Append(" FORMAT JSONEachRow\n");
            foreach (var row in rows) sb.Append(JsonSerializer.Serialize(row)).Append('\n');
            await PostAsync(sb.ToString(), withDatabase: true, CancellationToken.None);
        }
        catch (ClickHouseUnavailableException) { throw; }
        catch (Exception e)
        {
            Console.Error.WriteLine(e);
            _logger.LogError(e, "ClickHouse 写入失败: {Table} ({Count} 行)", table, rows.Count);
            throw new ClickHouseUnavailableException();
        }
    }

    // 统一 POST：SQL 在请求体，库名/查询参数走 URL query，认证走 X-ClickHouse-* 头
    private async Task<string> PostAsync(string sql, bool withDatabase, CancellationToken ct, IReadOnlyDictionary<string, object?>? parameters = null)
    {
        var query = new StringBuilder();
        if (withDatabase) query.Append("database=").Append(Uri.EscapeDataString(_cfg.ClickHouse.Database));
        if (parameters != null)
            foreach (var kv in parameters)
            {
                if (query.Length > 0) query.Append('&');
                // CH HTTP 参数化：URL 传 param_<name>，SQL 用 {<name>:Type} 引用（防注入）
                query.Append("param_").Append(Uri.EscapeDataString(kv.Key)).Append('=')
                     .Append(Uri.EscapeDataString(kv.Value?.ToString() ?? ""));
            }

        var url = query.Length > 0 ? $"{_cfg.ClickHouse.Url}/?{query}" : $"{_cfg.ClickHouse.Url}/";
        using var req = new HttpRequestMessage(HttpMethod.Post, url) { Content = new StringContent(sql, Encoding.UTF8) };
        req.Headers.TryAddWithoutValidation("X-ClickHouse-User", _cfg.ClickHouse.User);
        req.Headers.TryAddWithoutValidation("X-ClickHouse-Key", _cfg.ClickHouse.Password);

        var http = _httpFactory.CreateClient();
        using var resp = await http.SendAsync(req, ct);
        var text = await resp.Content.ReadAsStringAsync(ct);
        if (!resp.IsSuccessStatusCode)
            throw new Exception($"ClickHouse HTTP {(int)resp.StatusCode}: {(text.Length > 500 ? text[..500] : text)}");
        return text;
    }

    // JSONEachRow：换行分隔的 JSON 对象，逐行解析
    private static List<JsonObject> ParseJsonEachRow(string body)
    {
        var rows = new List<JsonObject>();
        if (string.IsNullOrWhiteSpace(body)) return rows;
        foreach (var line in body.Split('\n'))
        {
            var trimmed = line.Trim();
            if (trimmed.Length == 0) continue;
            if (JsonNode.Parse(trimmed) is JsonObject obj) rows.Add(obj);
        }
        return rows;
    }
}
