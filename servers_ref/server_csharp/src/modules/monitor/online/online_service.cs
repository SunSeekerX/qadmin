using System.Text.Json.Nodes;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Infrastructure.Redis;

namespace QAdmin.Modules.Monitor;

// 在线用户：扫描 qadmin:admin:online:* 解析 JSON（AdminOnlineFields），按 ipaddr/userName 过滤后返回。
// 字节级对齐 NestJS online.service.ts：list 返回 { rows, total }，强退按 jwtToken 精确撤销单会话。
public sealed class OnlineService
{
    private readonly IConnectionMultiplexer _mux;
    public OnlineService(IConnectionMultiplexer mux) => _mux = mux;

    private IDatabase Db => _mux.GetDatabase();

    // 对齐 NestJS online()：scan qadmin:admin:online:* → 解析 JSON → 仅保留有 userName 的项
    // → 按 ipaddr/userName 子串过滤（双条件 AND，空串恒真）→ { rows, total }
    public async Task<PageResult<JsonObject>> ListAsync(string? ipaddr, string? userName)
    {
        ipaddr ??= "";
        userName ??= "";
        var server = _mux.GetServer(_mux.GetEndPoints()[0]);
        var all = new List<JsonObject>();
        await foreach (var key in server.KeysAsync(pattern: RedisKeys.AdminOnlineAllPattern))
        {
            var val = await Db.StringGetAsync(key);
            if (val.IsNullOrEmpty) continue;
            JsonObject? o;
            try { o = JsonNode.Parse((string)val!)?.AsObject(); } catch { continue; }
            // 对齐 NestJS：仅 data && data.userName 时入列
            if (o == null) continue;
            var uName = o["userName"]?.ToString();
            if (string.IsNullOrEmpty(uName)) continue;
            all.Add(o);
        }
        // 对齐 NestJS filter：item.ipaddr?.includes(ipaddr) && item.userName?.includes(userName)
        var rows = all.Where(item =>
            (item["ipaddr"]?.ToString() ?? "").Contains(ipaddr) &&
            (item["userName"]?.ToString() ?? "").Contains(userName)).ToList();
        return new PageResult<JsonObject>(rows, rows.Count);
    }

    // 单条强退：只踢指定 session，不影响同用户的其他会话。
    // 对齐 NestJS deletOnline：取出 jwtToken，从单会话 token / 多会话 Set 移除，再删 online key。
    public async Task ForceLogoutAsync(string tokenKey)
    {
        var raw = await Db.StringGetAsync(tokenKey);
        if (raw.IsNullOrEmpty) return;

        try
        {
            var o = JsonNode.Parse((string)raw!)?.AsObject();
            var jwt = o?["jwtToken"]?.ToString();
            if (!string.IsNullOrEmpty(jwt))
            {
                // 对齐 NestJS：strip 前缀后 split(':')，userId 取首段
                var parts = tokenKey.Replace("qadmin:admin:online:", "").Split(':');
                var userId = parts[0];
                // 从单会话 token key 移除（仅匹配时）
                var single = await Db.StringGetAsync(RedisKeys.AdminToken(userId));
                if (!single.IsNullOrEmpty && single == jwt) await Db.KeyDeleteAsync(RedisKeys.AdminToken(userId));
                // 从多会话 Set 移除该条 token
                await Db.SetRemoveAsync(RedisKeys.AdminTokens(userId), jwt);
            }
        }
        catch { /* 损坏值，仍删 online key */ }

        // 只删除这条 online key
        await Db.KeyDeleteAsync(tokenKey);
    }
}
