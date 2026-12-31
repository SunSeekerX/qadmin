using QAdmin.Infrastructure.Jwt;
using StackExchange.Redis;

namespace QAdmin.Infrastructure.Redis;

// 固定 JWT，多端按 sid 隔离空闲 TTL。旧 Set 仅兼容旧 JWT，不随新会话续期。
internal static class AdminSessions
{
    private static RedisKey[] Keys(long uid, string sid) =>
    [
        RedisKeys.AdminToken(uid), RedisKeys.AdminSessionToken(uid, sid), RedisKeys.AdminTokens(uid),
        sid.Length == 0 ? RedisKeys.AdminOnline(uid) : RedisKeys.AdminOnlineSession(uid, sid)
    ];

    internal static RedisKey[] CacheKeys(long uid) =>
    [
        RedisKeys.AdminName(uid), RedisKeys.AdminNickName(uid), RedisKeys.AdminDeptId(uid),
        RedisKeys.AdminDeptName(uid), RedisKeys.AdminPermissions(uid), RedisKeys.AdminRoleKeys(uid), RedisKeys.AdminRoles(uid)
    ];

    // 实际到期时间（毫秒），0 已下线，-1 密码版本变更。
    internal static async Task<long> TouchAsync(IDatabase db, JwtClaims claims, string token)
    {
        var uid = claims.UserId;
        RedisKey[] keys = [.. Keys(uid, claims.Sid), RedisKeys.AdminVersion(uid), .. CacheKeys(uid)];
        RedisValue[] args = [token, claims.IdleSeconds, claims.MaxExpireAt, claims.Pv, DateTimeOffset.UtcNow.ToUnixTimeMilliseconds()];
        return (long)await db.ScriptEvaluateAsync(TOUCH, keys, args);
    }

    internal static Task RevokeAsync(IDatabase db, long uid, string sid, string token) =>
        db.ScriptEvaluateAsync(REVOKE, Keys(uid, sid), new RedisValue[] { token });

    internal static async Task ClearAsync(IConnectionMultiplexer mux, int uid)
    {
        var db = mux.GetDatabase();
        await db.KeyDeleteAsync(new RedisKey[] { RedisKeys.AdminToken(uid), RedisKeys.AdminTokens(uid), RedisKeys.AdminOnline(uid) });
        var server = mux.GetServer(mux.GetEndPoints()[0]);
        foreach (var pattern in new[] { RedisKeys.AdminSessionToken(uid, "*"), RedisKeys.AdminOnlinePattern(uid) })
            await foreach (var key in server.KeysAsync(pattern: pattern))
                await db.KeyDeleteAsync(key);
    }

    internal static async Task InvalidateSecurityAsync(IConnectionMultiplexer mux, int uid)
    {
        await ClearAsync(mux, uid);
        var db = mux.GetDatabase();
        await db.KeyDeleteAsync(new RedisKey[]
        {
            RedisKeys.AdminPermissions(uid), RedisKeys.AdminRoleKeys(uid), RedisKeys.AdminRoles(uid),
            RedisKeys.AdminDeptId(uid), RedisKeys.AdminDeptName(uid),
        });
        await db.StringIncrementAsync(RedisKeys.AdminVersion(uid));
    }

    private const string TOUCH = """
        local idle = tonumber(ARGV[2]) * 1000
        local key = KEYS[1]
        if redis.call('GET', key) ~= ARGV[1] then
          if idle > 0 and redis.call('GET', KEYS[2]) == ARGV[1] then
            key = KEYS[2]
          elseif idle == 0 and redis.call('SISMEMBER', KEYS[3], ARGV[1]) == 1 then
            key = KEYS[3]
          else
            return 0
          end
        end
        if redis.call('GET', KEYS[5]) ~= ARGV[4] then return -1 end
        local now = tonumber(ARGV[5])
        local remaining = tonumber(ARGV[3]) - now
        if remaining <= 0 then return 0 end
        local ttl = redis.call('PTTL', key)
        if ttl == -1 then ttl = remaining end
        if ttl <= 0 then return 0 end
        local target = math.min(idle, remaining)
        local step = math.min(3600000, math.floor(idle / 3))
        if target > ttl and idle - ttl >= step then
          redis.call('PEXPIRE', key, target)
          redis.call('PEXPIRE', KEYS[4], target)
          for i = 6, #KEYS do
            local old = redis.call('PTTL', KEYS[i])
            if old >= 0 and old < target then redis.call('PEXPIRE', KEYS[i], target) end
          end
          ttl = target
        end
        return now + math.min(ttl, remaining)
        """;

    internal const string CACHE = """
        local target = tonumber(ARGV[1]) * 1000
        for i, key in ipairs(KEYS) do
          local ttl = redis.call('PTTL', key)
          if ttl == -1 then
            redis.call('SET', key, ARGV[i+1])
          else
            redis.call('SET', key, ARGV[i+1], 'PX', math.max(ttl, target))
          end
        end
        return 1
        """;

    internal const string ONLINE = """
        local key = KEYS[1]
        if redis.call('GET', key) ~= ARGV[1] then
          key = KEYS[2]
          if redis.call('GET', key) ~= ARGV[1] then return 0 end
        end
        local ttl = redis.call('PTTL', key)
        if ttl <= 0 then return 0 end
        redis.call('SET', KEYS[3], ARGV[2], 'PX', ttl)
        return 1
        """;

    private const string REVOKE = """
        local removed = redis.call('SREM', KEYS[3], ARGV[1])
        for i = 1, 2 do
          if redis.call('GET', KEYS[i]) == ARGV[1] then
            removed = removed + redis.call('DEL', KEYS[i])
          end
        end
        if removed > 0 then redis.call('DEL', KEYS[4]) end
        return removed
        """;
}
