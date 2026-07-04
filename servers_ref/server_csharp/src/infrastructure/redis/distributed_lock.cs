using System.Security.Cryptography;
using StackExchange.Redis;

namespace QAdmin.Infrastructure.Redis;

// 分布式锁：SET NX PX + compare-and-pexpire 续租 + compare-and-del 释放。
// 锁 key 字面量与 NestJS 一致 → 多后端 cron 抢同一把锁，全局只跑一次。
// Lua 逐字照抄 server/src/shared/lua_scripts.ts。
public sealed class DistributedLock
{
    private readonly IConnectionMultiplexer _mux;
    private readonly ILogger<DistributedLock> _logger;

    private const string LuaRenew = @"
if redis.call('GET', KEYS[1]) == ARGV[1] then
  redis.call('PEXPIRE', KEYS[1], tonumber(ARGV[2]))
  return 1
end
return 0";

    private const string LuaRelease = @"
if redis.call('GET', KEYS[1]) == ARGV[1] then
  redis.call('DEL', KEYS[1])
  return 1
end
return 0";

    public DistributedLock(IConnectionMultiplexer mux, ILogger<DistributedLock> logger)
    {
        _mux = mux;
        _logger = logger;
    }

    private IDatabase Db => _mux.GetDatabase();

    private static string NewToken()
    {
        var bytes = RandomNumberGenerator.GetBytes(16);
        return Convert.ToHexString(bytes).ToLowerInvariant();
    }

    public async Task<string?> TryAcquireAsync(string key, int ttlMs)
    {
        var token = NewToken();
        var ok = await Db.StringSetAsync(key, token, TimeSpan.FromMilliseconds(ttlMs), When.NotExists);
        return ok ? token : null;
    }

    public async Task<bool> RenewAsync(string key, string token, int ttlMs)
    {
        var r = await Db.ScriptEvaluateAsync(LuaRenew, new RedisKey[] { key }, new RedisValue[] { token, ttlMs });
        return (long)r == 1;
    }

    public async Task<bool> ReleaseAsync(string key, string token)
    {
        var r = await Db.ScriptEvaluateAsync(LuaRelease, new RedisKey[] { key }, new RedisValue[] { token });
        return (long)r == 1;
    }

    // 获取锁 → ttl/3 周期续租 → 执行 → 释放。抢不到锁返回 false（不执行）。
    public async Task<bool> WithLockAsync(string key, Func<Task> fn, int ttlMs = 30_000)
    {
        var token = await TryAcquireAsync(key, ttlMs);
        if (token == null) return false;

        using var cts = new CancellationTokenSource();
        var renewMs = Math.Max(ttlMs / 3, 1000);
        var renewTask = Task.Run(async () =>
        {
            while (!cts.Token.IsCancellationRequested)
            {
                try { await Task.Delay(renewMs, cts.Token); }
                catch (TaskCanceledException) { break; }
                var ok = await RenewAsync(key, token, ttlMs).ContinueWith(t => t.IsFaulted ? false : t.Result);
                if (!ok) { _logger.LogWarning("锁续租失败: {Key}", key); break; }
            }
        });

        try { await fn(); return true; }
        finally
        {
            cts.Cancel();
            try { await ReleaseAsync(key, token); } catch (Exception e) { _logger.LogWarning(e, "释放分布式锁失败: {Key}", key); }
        }
    }
}
