using System.Text.Json;
using StackExchange.Redis;

namespace QAdmin.Infrastructure.Redis;

// 读取登录态派生缓存（权限/角色/名称/部门），供鉴权/权限/数据权限/操作日志中间件使用。
// 这些 key 在 getInfo 时由登录链路写入（NestJS 命名）。
public sealed class AuthCache
{
    private readonly IConnectionMultiplexer _mux;

    public AuthCache(IConnectionMultiplexer mux) => _mux = mux;

    private IDatabase Db => _mux.GetDatabase();

    public async Task<List<string>> GetPermissionsAsync(long uid)
    {
        var raw = await Db.StringGetAsync(RedisKeys.AdminPermissions(uid));
        return ParseStringArray(raw);
    }

    public async Task<List<string>> GetRoleKeysAsync(long uid)
    {
        var raw = await Db.StringGetAsync(RedisKeys.AdminRoleKeys(uid));
        return ParseStringArray(raw);
    }

    // 角色对象数组原始 JSON（含 roleId/roleKey/dataScope），供数据权限计算
    public async Task<List<RoleScope>> GetRolesAsync(long uid)
    {
        var raw = await Db.StringGetAsync(RedisKeys.AdminRoles(uid));
        if (raw.IsNullOrEmpty) return new();
        try
        {
            return JsonSerializer.Deserialize<List<RoleScope>>((string)raw!,
                new JsonSerializerOptions { PropertyNamingPolicy = JsonNamingPolicy.CamelCase }) ?? new();
        }
        catch { return new(); }
    }

    public async Task<string?> GetNameAsync(long uid) => await Db.StringGetAsync(RedisKeys.AdminName(uid));
    public async Task<string?> GetNickNameAsync(long uid) => await Db.StringGetAsync(RedisKeys.AdminNickName(uid));
    public async Task<string?> GetDeptNameAsync(long uid) => await Db.StringGetAsync(RedisKeys.AdminDeptName(uid));
    public async Task<string?> GetDeptIdAsync(long uid) => await Db.StringGetAsync(RedisKeys.AdminDeptId(uid));

    private static List<string> ParseStringArray(RedisValue raw)
    {
        if (raw.IsNullOrEmpty) return new();
        try { return JsonSerializer.Deserialize<List<string>>((string)raw!) ?? new(); }
        catch { return new(); }
    }
}

public sealed class RoleScope
{
    public int RoleId { get; set; }
    public string RoleKey { get; set; } = "";
    public string DataScope { get; set; } = "1";
}
