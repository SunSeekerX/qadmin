using System.Text.Json;
using SqlSugar;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Infrastructure.Redis;
using QAdmin.Infrastructure.Tenant;

namespace QAdmin.Modules.System;

public sealed class UserService
{
    private readonly ISqlSugarClient _db;
    private readonly IConnectionMultiplexer _mux;

    public UserService(ISqlSugarClient db, IConnectionMultiplexer mux)
    {
        _db = db;
        _mux = mux;
    }

    private IDatabase Redis => _mux.GetDatabase();

    // 超级管理员账号(user_id=1)是权限锚点，受保护，禁止停用/改角色/重置密码/删除（对齐 NestJS user.service SUPER_ADMIN_USER_ID）
    private const int SuperAdminUserId = 1;

    private static void AssertNotSuperAdminUser(int userId)
    {
        if (userId == SuperAdminUserId) throw new ApiException("超级管理员账号受保护，不允许该操作");
    }

    // 禁止经管理接口把超级管理员角色(role_key='admin'/role_id=1)授予账号，防绕过角色锚点保护
    private async Task AssertNoSuperAdminRoleAsync(List<int> roleIds)
    {
        if (roleIds.Count == 0) return;
        var hit = await _db.Queryable<SysRole>()
            .AnyAsync(r => roleIds.Contains(r.RoleId) && (r.RoleKey == "admin" || r.RoleId == 1));
        if (hit) throw new ApiException("超级管理员角色不允许通过该接口分配");
    }

    // ===== 查询（登录链路用） =====

    // 登录用：对齐 NestJS findOneByUsername，过滤 del_flag='0' 且 status='0'（停用用户登录时按"用户名或密码错误"挡掉）
    public async Task<SysUser?> FindByUserNameAsync(string userName) =>
        await _db.Queryable<SysUser>().Where(u => u.UserName == userName && u.DelFlag == "0" && u.Status == "0").FirstAsync();

    public async Task<SysUser?> FindByIdAsync(int userId) =>
        await _db.Queryable<SysUser>().Where(u => u.UserId == userId && u.DelFlag == "0").FirstAsync();

    // 加载用户 + 部门 + 角色 + 岗位（getInfo / getRouters / detail / profile）
    public async Task<SysUser?> LoadUserWithRelationsAsync(int userId, string? dataScope = null)
    {
        var user = string.IsNullOrEmpty(dataScope) ? await FindByIdAsync(userId)
            : (await _db.Ado.SqlQueryAsync<SysUser>(
                "SELECT `user`.* FROM sys_user `user` LEFT JOIN sys_dept dept ON `user`.dept_dept_id=dept.dept_id "
                + "WHERE `user`.user_id=@uid AND `user`.del_flag='0' AND " + dataScope + TenantContext.SqlAnd("`user`"),
                new { uid = userId })).FirstOrDefault();
        if (user == null) return null;
        user.Roles = await LoadRolesAsync(userId);
        user.Posts = await _db.Ado.SqlQueryAsync<SysPost>(
            "SELECT p.* FROM sys_post p INNER JOIN sys_user_post up ON up.post_id=p.post_id WHERE up.user_id=@uid"
            + TenantContext.SqlAnd("p"),
            new { uid = userId });
        if (user.DeptId is int dId)
        {
            var dept = await _db.Queryable<SysDept>().Where(d => d.DeptId == dId).FirstAsync();
            if (dept != null) user.Dept = new { deptId = dept.DeptId, deptName = dept.DeptName };
        }
        return user;
    }

    public async Task<List<SysRole>> LoadRolesAsync(int userId) =>
        await _db.Ado.SqlQueryAsync<SysRole>(
            "SELECT r.* FROM sys_role r INNER JOIN sys_user_role ur ON ur.role_id=r.role_id " +
            "WHERE ur.user_id=@uid AND r.del_flag='0' AND r.status='0'" + TenantContext.SqlAnd("r"),
            new { uid = userId });

    public async Task<List<SysRole>> ListAllRolesAsync() =>
        await _db.Queryable<SysRole>().Where(r => r.DelFlag == "0").OrderBy(r => r.RoleSort).ToListAsync();

    // ===== 列表和详情共用目标用户 user / dept 数据范围 =====
    public async Task<PageResult<SysUser>> ListAsync(ReqUserList req, string dataScope)
    {
        var where = " WHERE `user`.del_flag='0' ";
        var pars = new List<SugarParameter>();
        if (!string.IsNullOrEmpty(req.UserName)) { where += " AND `user`.user_name LIKE @un "; pars.Add(new("@un", "%" + req.UserName + "%")); }
        if (!string.IsNullOrEmpty(req.Phonenumber)) { where += " AND `user`.phonenumber LIKE @ph "; pars.Add(new("@ph", "%" + req.Phonenumber + "%")); }
        if (!string.IsNullOrEmpty(req.Status)) { where += " AND `user`.status=@st "; pars.Add(new("@st", req.Status)); }
        if (req.DeptId is int d) { where += $" AND CONCAT('.', dept.mpath) LIKE '%.{d}.%' "; }
        if (!string.IsNullOrEmpty(req.BeginTime)) { where += " AND `user`.create_time >= @bt "; pars.Add(new("@bt", TimeUtil.ParseBizTimeToUtc(req.BeginTime!))); }
        if (!string.IsNullOrEmpty(req.EndTime)) { where += " AND `user`.create_time <= @et "; pars.Add(new("@et", TimeUtil.BizDateNextDayUtc(req.EndTime!))); }
        if (!string.IsNullOrEmpty(dataScope)) where += " AND " + dataScope;
        where += TenantContext.SqlAnd("`user`"); // raw SQL 租户隔离（全局过滤器管不到裸 SQL）

        var from = " FROM `sys_user` `user` " +
                   "LEFT JOIN sys_dept dept ON `user`.dept_dept_id = dept.dept_id ";
        var total = Convert.ToInt64(await _db.Ado.GetScalarAsync(
            $"SELECT COUNT(DISTINCT `user`.user_id){from}{where}", pars));
        var rows = await _db.Ado.SqlQueryAsync<SysUser>(
            $"SELECT `user`.*{from}{where} GROUP BY `user`.user_id ORDER BY `user`.create_time ASC LIMIT {req.Offset},{req.Limit}", pars);

        // 装配嵌套部门名
        var deptIds = rows.Where(u => u.DeptId is > 0).Select(u => u.DeptId!.Value).Distinct().ToList();
        if (deptIds.Count > 0)
        {
            var depts = (await _db.Queryable<SysDept>().Where(dp => deptIds.Contains(dp.DeptId)).ToListAsync())
                .ToDictionary(dp => dp.DeptId, dp => dp.DeptName);
            foreach (var u in rows)
                if (u.DeptId is int did && depts.TryGetValue(did, out var dn))
                    u.Dept = new { deptId = did, deptName = dn };
        }
        return new PageResult<SysUser>(rows, total);
    }

    // ===== 写操作 =====

    public async Task AddUserAsync(ReqAddUser req, string operatorName)
    {
        var exists = await _db.Queryable<SysUser>().AnyAsync(u => u.UserName == req.UserName && u.DelFlag == "0");
        if (exists) throw new ApiException("该用户名已存在，请更换");
        await AssertNoSuperAdminRoleAsync(req.RoleIds);
        await EnsureDeptIdInTenantAsync(req.DeptId);
        await EnsureRoleIdsInTenantAsync(req.RoleIds);
        await EnsurePostIdsInTenantAsync(req.PostIds);
        await ValidAccountCountAsync(TenantContext.CurrentTenantId, 1);
        var (hash, salt) = CryptoUtil.HashPassword(req.Password);
        var now = TimeUtil.NowUtc;
        var user = new SysUser
        {
            UserName = req.UserName, NickName = req.NickName, Password = hash, Salt = salt,
            DeptId = req.DeptId, Email = req.Email, Phonenumber = req.Phonenumber, Sex = req.Sex,
            Status = req.Status, Remark = req.Remark, CreateBy = operatorName, UpdateBy = operatorName,
            CreateTime = now, UpdateTime = now,
        };
        var uid = await _db.Insertable(user).ExecuteReturnIdentityAsync();
        await SetUserRolesPosts(uid, req.RoleIds, req.PostIds);
    }

    public async Task UpdateUserAsync(ReqUpdateUser req, string operatorName)
    {
        var user = await FindByIdAsync(req.UserId) ?? throw new ApiException("该用户不存在");
        AssertNotSuperAdminUser(req.UserId);
        // 用户名排重：改成已被他人占用的用户名则拒绝（按租户+未删除过滤，排除自身）
        if (!string.IsNullOrEmpty(req.UserName))
        {
            var sameName = await _db.Queryable<SysUser>()
                .Where(u => u.UserName == req.UserName && u.DelFlag == "0" && u.UserId != req.UserId).AnyAsync();
            if (sameName) throw new ApiException("该用户名已存在，请更换");
        }
        await AssertNoSuperAdminRoleAsync(req.RoleIds);
        await EnsureDeptIdInTenantAsync(req.DeptId);
        await EnsureRoleIdsInTenantAsync(req.RoleIds);
        await EnsurePostIdsInTenantAsync(req.PostIds);
        await _db.Updateable<SysUser>()
            .SetColumns(u => new SysUser
            {
                UserName = req.UserName, NickName = req.NickName, DeptId = req.DeptId, Email = req.Email, Phonenumber = req.Phonenumber,
                Sex = req.Sex, Status = req.Status, Remark = req.Remark, UpdateBy = operatorName, UpdateTime = TimeUtil.NowUtc,
            })
            .Where(u => u.UserId == req.UserId).ExecuteCommandAsync();
        await SetUserRolesPosts(req.UserId, req.RoleIds, req.PostIds);
        await InvalidateSecurityCacheAsync(req.UserId); // 角色/部门/状态可能变，强制重登
    }

    public async Task DeleteAsync(List<int> userIds, string operatorName)
    {
        if (userIds.Contains(SuperAdminUserId)) throw new ApiException("超级管理员账号不允许删除");
        await _db.Updateable<SysUser>()
            .SetColumns(u => new SysUser { DelFlag = "2", UpdateBy = operatorName, UpdateTime = TimeUtil.NowUtc })
            .Where(u => userIds.Contains(u.UserId)).ExecuteCommandAsync();
        foreach (var id in userIds) await ClearAllUserCacheAsync(id);
    }

    public async Task ResetPwdAsync(int userId, string password, string operatorName)
    {
        AssertNotSuperAdminUser(userId);
        var (hash, salt) = CryptoUtil.HashPassword(password);
        await _db.Updateable<SysUser>()
            .SetColumns(u => new SysUser { Password = hash, Salt = salt, UpdateBy = operatorName, UpdateTime = TimeUtil.NowUtc })
            .Where(u => u.UserId == userId).ExecuteCommandAsync();
        await InvalidateSessionsAsync(userId, bumpVersion: true);
    }

    public async Task ChangeStatusAsync(int userId, string status, string operatorName)
    {
        AssertNotSuperAdminUser(userId);
        var user = await FindByIdAsync(userId);
        if (user == null) return;
        await _db.Updateable<SysUser>()
            .SetColumns(u => new SysUser { Status = status, UpdateBy = operatorName, UpdateTime = TimeUtil.NowUtc })
            .Where(u => u.UserId == userId).ExecuteCommandAsync();
        if (user.Status != status) await InvalidateSecurityCacheAsync(userId);
    }

    public async Task UpdateProfileAsync(int userId, Dictionary<string, object?> patch)
    {
        var up = _db.Updateable<SysUser>().Where(u => u.UserId == userId);
        // 仅放行白名单字段。System.Text.Json 把 object? 反序列化为 JsonElement，
        // SqlSugar 不识别该类型，需拆成底层字符串（这些列均为字符串列）再传参。
        if (patch.TryGetValue("nickName", out var nn)) up = up.SetColumns("nick_name", ToDbString(nn));
        if (patch.TryGetValue("email", out var em)) up = up.SetColumns("email", ToDbString(em));
        if (patch.TryGetValue("phonenumber", out var ph)) up = up.SetColumns("phonenumber", ToDbString(ph));
        if (patch.TryGetValue("sex", out var sx)) up = up.SetColumns("sex", ToDbString(sx));
        if (patch.TryGetValue("avatar", out var av)) up = up.SetColumns("avatar", ToDbString(av));
        up = up.SetColumns("update_time", TimeUtil.NowUtc);
        await up.ExecuteCommandAsync();
    }

    // JsonElement/原始值 → 字符串（null 保持 null）
    private static string? ToDbString(object? v) => v switch
    {
        null => null,
        JsonElement je => je.ValueKind == JsonValueKind.Null ? null : je.ToString(),
        _ => v.ToString(),
    };

    public async Task UpdateSelfPwdAsync(int userId, string oldPwd, string newPwd)
    {
        var user = await FindByIdAsync(userId) ?? throw new ApiException("用户不存在");
        if (!CryptoUtil.VerifyPassword(oldPwd, user.Salt, user.Password)) throw new ApiException("旧密码错误");
        var (hash, salt) = CryptoUtil.HashPassword(newPwd);
        await _db.Updateable<SysUser>()
            .SetColumns(u => new SysUser { Password = hash, Salt = salt, UpdateTime = TimeUtil.NowUtc })
            .Where(u => u.UserId == userId).ExecuteCommandAsync();
        await InvalidateSessionsAsync(userId, bumpVersion: true);
    }

    public async Task<object> AuthRoleAsync(int userId)
    {
        var user = await LoadUserWithRelationsAsync(userId);
        var assigned = (user?.Roles ?? new()).Select(r => r.RoleId).ToHashSet();
        var allRoles = await ListAllRolesAsync();
        foreach (var r in allRoles) r.Flag = assigned.Contains(r.RoleId);
        return new { user, roles = allRoles };
    }

    public async Task UpdateAuthRoleAsync(int userId, List<int> roleIds, string operatorName)
    {
        AssertNotSuperAdminUser(userId);
        await AssertNoSuperAdminRoleAsync(roleIds);
        await EnsureRoleIdsInTenantAsync(roleIds);
        await _db.Updateable<SysUser>()
            .SetColumns(u => new SysUser { UpdateBy = operatorName, UpdateTime = TimeUtil.NowUtc })
            .Where(u => u.UserId == userId).ExecuteCommandAsync();
        await _db.Deleteable<UserRolesRole>().Where(ur => ur.UserUserId == userId).ExecuteCommandAsync();
        if (roleIds.Count > 0)
            await _db.Insertable(roleIds.Select(rid => new UserRolesRole { UserUserId = userId, RoleRoleId = rid }).ToList()).ExecuteCommandAsync();
        await InvalidateSecurityCacheAsync(userId);
    }

    private async Task SetUserRolesPosts(int userId, List<int> roleIds, List<int> postIds)
    {
        await EnsureRoleIdsInTenantAsync(roleIds);
        await EnsurePostIdsInTenantAsync(postIds);
        await _db.Deleteable<UserRolesRole>().Where(ur => ur.UserUserId == userId).ExecuteCommandAsync();
        await _db.Deleteable<UserPostsPost>().Where(up => up.UserUserId == userId).ExecuteCommandAsync();
        if (roleIds.Count > 0)
            await _db.Insertable(roleIds.Select(rid => new UserRolesRole { UserUserId = userId, RoleRoleId = rid }).ToList()).ExecuteCommandAsync();
        if (postIds.Count > 0)
            await _db.Insertable(postIds.Select(pid => new UserPostsPost { UserUserId = userId, PostPostId = pid }).ToList()).ExecuteCommandAsync();
    }

    private async Task EnsureDeptIdInTenantAsync(int? deptId)
    {
        if (deptId is not int did || did <= 0) return;
        var exists = await _db.Queryable<SysDept>().AnyAsync(d => d.DeptId == did && d.DelFlag == "0");
        if (!exists) throw new ApiException("部门不存在或不属于当前租户");
    }

    private async Task EnsureRoleIdsInTenantAsync(List<int> roleIds)
    {
        if (roleIds.Count == 0) return;
        var valid = await _db.Queryable<SysRole>().Where(r => roleIds.Contains(r.RoleId) && r.DelFlag == "0").Select(r => r.RoleId).ToListAsync();
        if (valid.Count != roleIds.Count) throw new ApiException("角色不存在或不属于当前租户");
    }

    private async Task EnsurePostIdsInTenantAsync(List<int> postIds)
    {
        if (postIds.Count == 0) return;
        var valid = await _db.Queryable<SysPost>().Where(p => postIds.Contains(p.PostId)).Select(p => p.PostId).ToListAsync();
        if (valid.Count != postIds.Count) throw new ApiException("岗位不存在或不属于当前租户");
    }

    // 校验当前租户账号数未超套餐上限（account_count=0 不限；多租户关闭或平台租户 tenant_id=0 不限），对齐 NestJS validAccountCount
    private async Task ValidAccountCountAsync(int tenantId, int addCount)
    {
        if (!TenantContext.Enabled || tenantId == 0) return;
        var tenant = await _db.Queryable<SysTenant>().Where(t => t.TenantId == tenantId && t.DelFlag == "0").FirstAsync();
        if (tenant == null || tenant.AccountCount <= 0) return;
        var current = await _db.Queryable<SysUser>().Where(u => u.TenantId == tenantId && u.DelFlag == "0").CountAsync();
        if (current + addCount > tenant.AccountCount)
            throw new ApiException($"当前租户账号数已达上限（{tenant.AccountCount}），无法新增");
    }

    // Excel 导入：先校验配额与全部行，任一行非法即整批拒绝（不静默跳过），再批量插入（对齐 NestJS insert）
    public async Task<int> ImportUsersAsync(List<ImportUserRow> rows, string operatorName)
    {
        var tenantId = TenantContext.CurrentTenantId;
        await ValidAccountCountAsync(tenantId, rows.Count);
        var now = TimeUtil.NowUtc;
        var users = new List<SysUser>();
        foreach (var row in rows)
        {
            if (string.IsNullOrWhiteSpace(row.UserName) || string.IsNullOrWhiteSpace(row.NickName) || string.IsNullOrWhiteSpace(row.Password))
                throw new ApiException("用户账号、用户昵称、用户密码不能为空");
            if (await _db.Queryable<SysUser>().AnyAsync(u => u.UserName == row.UserName && u.DelFlag == "0"))
                throw new ApiException("用户账号已存在，请检查");
            var deptId = ParseOptionalInt(row.DeptId, "deptId");
            var roleIds = ParseIdList(row.RoleIds, "roleIds");
            var postIds = ParseIdList(row.PostIds, "postIds");
            await EnsureDeptIdInTenantAsync(deptId);
            if (roleIds.Count > 0)
            {
                await AssertNoSuperAdminRoleAsync(roleIds);
                await EnsureRoleIdsInTenantAsync(roleIds);
            }
            if (postIds.Count > 0) await EnsurePostIdsInTenantAsync(postIds);
            var (hash, salt) = CryptoUtil.HashPassword(row.Password!);
            users.Add(new SysUser
            {
                UserName = row.UserName!, NickName = row.NickName!, Password = hash, Salt = salt,
                DeptId = deptId, Email = row.Email, Phonenumber = row.Phonenumber, Sex = row.Sex ?? "0",
                Status = row.Status ?? "0", CreateBy = operatorName, UpdateBy = operatorName,
                TenantId = tenantId, CreateTime = now, UpdateTime = now,
            });
        }
        if (users.Count == 0) return 0;
        await _db.Insertable(users).ExecuteCommandAsync();
        return users.Count;
    }

    private static int? ParseOptionalInt(string? raw, string fieldName)
    {
        if (string.IsNullOrWhiteSpace(raw)) return null;
        if (int.TryParse(raw.Trim(), out var value)) return value;
        throw new ApiException($"{fieldName} 格式错误");
    }

    private static List<int> ParseIdList(string? raw, string fieldName)
    {
        if (string.IsNullOrWhiteSpace(raw)) return new();
        var ids = new List<int>();
        foreach (var segment in raw.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
        {
            if (!int.TryParse(segment, out var id)) throw new ApiException($"{fieldName} 格式错误");
            ids.Add(id);
        }
        return ids;
    }

    // ===== 分页偏好 =====

    public async Task<Dictionary<string, int>> GetPaginationAsync(int userId)
    {
        var row = await _db.Queryable<SysUiPref>().Where(p => p.UserId == userId).FirstAsync();
        if (row?.Pagination == null) return new();
        try { return JsonSerializer.Deserialize<Dictionary<string, int>>(row.Pagination) ?? new(); }
        catch (Exception e) { Serilog.Log.ForContext<UserService>().Warning(e, "解析分页偏好失败"); return new(); }
    }

    public async Task SetPaginationAsync(int userId, string key, int size)
    {
        var row = await _db.Queryable<SysUiPref>().Where(p => p.UserId == userId).FirstAsync();
        var map = new Dictionary<string, int>();
        if (row?.Pagination != null)
            try { map = JsonSerializer.Deserialize<Dictionary<string, int>>(row.Pagination) ?? new(); } catch { }
        map[key] = size;
        var json = JsonSerializer.Serialize(map);
        var now = TimeUtil.NowUtc;
        if (row == null)
            await _db.Insertable(new SysUiPref { UserId = userId, Pagination = json, CreateTime = now, UpdateTime = now }).ExecuteCommandAsync();
        else
            await _db.Updateable<SysUiPref>().SetColumns(p => new SysUiPref { Pagination = json, UpdateTime = now }).Where(p => p.Id == row.Id).ExecuteCommandAsync();
    }

    public static int[]? ParsePageSizes(string? configValue)
    {
        if (string.IsNullOrEmpty(configValue)) return null;
        try
        {
            var arr = JsonSerializer.Deserialize<int[]>(configValue);
            if (arr == null || arr.Length == 0 || arr.Any(x => x <= 0)) return null;
            return arr;
        }
        catch { return null; }
    }

    // ===== 缓存失效 =====

    private async Task ClearAllUserCacheAsync(int uid)
    {
        await Redis.KeyDeleteAsync(new RedisKey[]
        {
            RedisKeys.AdminToken(uid), RedisKeys.AdminTokens(uid), RedisKeys.AdminVersion(uid),
            RedisKeys.AdminName(uid), RedisKeys.AdminNickName(uid), RedisKeys.AdminDeptId(uid),
            RedisKeys.AdminDeptName(uid), RedisKeys.AdminPermissions(uid), RedisKeys.AdminRoleKeys(uid), RedisKeys.AdminRoles(uid),
        });
        await ClearOnlineSessionsAsync(uid);
    }

    private async Task InvalidateSessionsAsync(int uid, bool bumpVersion)
    {
        await Redis.KeyDeleteAsync(new RedisKey[] { RedisKeys.AdminToken(uid), RedisKeys.AdminTokens(uid) });
        await ClearOnlineSessionsAsync(uid);
        if (bumpVersion) await Redis.StringIncrementAsync(RedisKeys.AdminVersion(uid));
    }

    private async Task InvalidateSecurityCacheAsync(int uid)
    {
        await ClearOnlineSessionsAsync(uid);
        await Redis.KeyDeleteAsync(new RedisKey[]
        {
            RedisKeys.AdminToken(uid), RedisKeys.AdminTokens(uid),
            RedisKeys.AdminPermissions(uid), RedisKeys.AdminRoleKeys(uid), RedisKeys.AdminRoles(uid),
            RedisKeys.AdminDeptId(uid), RedisKeys.AdminDeptName(uid),
        });
        await Redis.StringIncrementAsync(RedisKeys.AdminVersion(uid));
    }

    private async Task ClearOnlineSessionsAsync(int uid)
    {
        await Redis.KeyDeleteAsync(RedisKeys.AdminOnline(uid));
        var server = _mux.GetServer(_mux.GetEndPoints()[0]);
        await foreach (var key in server.KeysAsync(pattern: RedisKeys.AdminOnlinePattern(uid)))
            await Redis.KeyDeleteAsync(key);
    }
}
