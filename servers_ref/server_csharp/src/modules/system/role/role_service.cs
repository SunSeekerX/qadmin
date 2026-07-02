using SqlSugar;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Infrastructure.Redis;
using QAdmin.Infrastructure.Tenant;

namespace QAdmin.Modules.System;

public sealed class RoleService
{
    private readonly ISqlSugarClient _db;
    private readonly IConnectionMultiplexer _mux;
    private readonly TenantService _tenantService;
    public RoleService(ISqlSugarClient db, IConnectionMultiplexer mux, TenantService tenantService) { _db = db; _mux = mux; _tenantService = tenantService; }

    // 非系统租户建/改角色时，所选菜单必须是本租户套餐菜单子集，防越套餐提权（对齐 NestJS assertMenusInTenantPackage）
    private async Task AssertMenusInTenantPackageAsync(List<int> menuIds)
    {
        if (TenantContext.IsIgnore || !TenantContext.Enabled) return;
        var tenantId = TenantContext.Current;
        if (tenantId is null or 0) return;
        var allowed = await _tenantService.GetTenantAllowedMenuIdsAsync(tenantId.Value);
        if (allowed == null) return;
        var allowedSet = allowed.ToHashSet();
        if (menuIds.Any(id => !allowedSet.Contains(id)))
            throw new ApiException("所选菜单超出当前租户套餐范围");
    }

    // 超级管理员角色(role_key='admin'/role_id=1)是权限锚点(getInfo 特判为 *:*:*)，禁止修改/删除/改成员（对齐 NestJS assertNotSuperAdminRole）
    private static void AssertNotSuperAdminRole(SysRole role)
    {
        if (role.RoleKey == "admin" || role.RoleId == 1)
            throw new ApiException("超级管理员角色受保护，不允许修改或删除");
    }

    // 角色成员经授权接口(selectAll/cancel)增删时也校验，防绕过角色锚点保护
    private async Task AssertNotSuperAdminRoleIdAsync(int roleId)
    {
        var role = await _db.Queryable<SysRole>().Where(r => r.RoleId == roleId).FirstAsync();
        if (role != null) AssertNotSuperAdminRole(role);
    }

    // ===== 查询 =====

    // 分页：过滤 roleName/roleKey/status + 时间范围，del_flag='0'，order role_sort,create_time
    // 对齐 NestJS select：只返回这几列
    public async Task<PageResult<object>> ListAsync(ReqRoleList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<SysRole>()
            .Where(r => r.DelFlag == "0")
            .WhereIF(!string.IsNullOrEmpty(req.RoleName), r => r.RoleName.Contains(req.RoleName!))
            .WhereIF(!string.IsNullOrEmpty(req.RoleKey), r => r.RoleKey.Contains(req.RoleKey!))
            .WhereIF(!string.IsNullOrEmpty(req.Status), r => r.Status == req.Status)
            .WhereIF(!string.IsNullOrEmpty(req.BeginTime), r => r.CreateTime >= TimeUtil.ParseBizTimeToUtc(req.BeginTime!))
            .WhereIF(!string.IsNullOrEmpty(req.EndTime), r => r.CreateTime <= TimeUtil.BizDateNextDayUtc(req.EndTime!))
            .OrderBy(r => r.RoleSort).OrderBy(r => r.CreateTime)
            .ToPageListAsync(req.PageNum, req.PageSize, total);

        // 对齐 NestJS select: ['roleId','roleName','roleKey','createTime','status','roleSort','createBy','remark']
        var list = rows.Select(r => (object)new
        {
            roleId = r.RoleId,
            roleName = r.RoleName,
            roleKey = r.RoleKey,
            createTime = r.CreateTime,
            status = r.Status,
            roleSort = r.RoleSort,
            createBy = r.CreateBy,
            remark = r.Remark,
        }).ToList();
        return new PageResult<object>(list, total);
    }

    // 通过 id 查询（单条返回整实体，配合控制器 { data } 壳）
    public async Task<SysRole?> GetByIdAsync(int roleId) =>
        await _db.Queryable<SysRole>().Where(r => r.RoleId == roleId).FirstAsync();

    // 导出用：拉全量（不分页），过滤同 list（del_flag='0' + roleName/roleKey/status）
    public async Task<List<SysRole>> ListForExportAsync(ReqRoleList req)
    {
        return await _db.Queryable<SysRole>()
            .Where(r => r.DelFlag == "0")
            .WhereIF(!string.IsNullOrEmpty(req.RoleName), r => r.RoleName.Contains(req.RoleName!))
            .WhereIF(!string.IsNullOrEmpty(req.RoleKey), r => r.RoleKey.Contains(req.RoleKey!))
            .WhereIF(!string.IsNullOrEmpty(req.Status), r => r.Status == req.Status)
            .OrderBy(r => r.RoleSort).OrderBy(r => r.CreateTime)
            .ToListAsync();
    }

    // ===== 写操作 =====

    // 建角色 + 按 menuIds 写 sys_role_menu（事务）
    public async Task AddAsync(ReqAddRole req, string operatorName)
    {
        await AssertMenusInTenantPackageAsync(req.MenuIds);
        // 新增：校验 roleKey 在当前租户内唯一（仅比对未删除行，防重复权限字符导致权限判定歧义）
        var dup = await _db.Queryable<SysRole>().Where(r => r.RoleKey == req.RoleKey && r.DelFlag == "0").AnyAsync();
        if (dup) throw new ApiException("角色权限字符已存在，请更换");
        var now = TimeUtil.NowUtc;
        var role = new SysRole
        {
            RoleName = req.RoleName, RoleKey = req.RoleKey, RoleSort = req.RoleSort, Status = req.Status,
            MenuCheckStrictly = req.MenuCheckStrictly, DeptCheckStrictly = req.DeptCheckStrictly, Remark = req.Remark,
            CreateBy = operatorName, UpdateBy = operatorName, CreateTime = now, UpdateTime = now,
        };
        await _db.Ado.UseTranAsync(async () =>
        {
            var roleId = await _db.Insertable(role).ExecuteReturnIdentityAsync();
            await SetRoleMenus(roleId, req.MenuIds);
        });
    }

    // 更新角色白名单列 + 重建 sys_role_menu（事务）
    public async Task UpdateAsync(ReqUpdateRole req, string operatorName)
    {
        await AssertMenusInTenantPackageAsync(req.MenuIds);
        var exist = await GetByIdAsync(req.RoleId) ?? throw new ApiException("角色不存在或不属于当前租户");
        AssertNotSuperAdminRole(exist);
        // 更新：校验 roleKey 在当前租户内唯一（未删除行）且排除自身，防改成与他角色相同的权限字符
        var dup = await _db.Queryable<SysRole>()
            .Where(r => r.RoleKey == req.RoleKey && r.DelFlag == "0" && r.RoleId != req.RoleId).AnyAsync();
        if (dup) throw new ApiException("角色权限字符已存在，请更换");
        await _db.Ado.UseTranAsync(async () =>
        {
            await _db.Updateable<SysRole>()
                .SetColumns(r => new SysRole
                {
                    RoleName = req.RoleName, RoleKey = req.RoleKey, RoleSort = req.RoleSort, Status = req.Status,
                    MenuCheckStrictly = req.MenuCheckStrictly, DeptCheckStrictly = req.DeptCheckStrictly,
                    Remark = req.Remark, UpdateBy = operatorName, UpdateTime = TimeUtil.NowUtc,
                })
                .Where(r => r.RoleId == req.RoleId).ExecuteCommandAsync();
            await _db.Deleteable<RoleMenusMenu>().Where(rm => rm.RoleRoleId == req.RoleId).ExecuteCommandAsync();
            await SetRoleMenus(req.RoleId, req.MenuIds);
        });
        await InvalidateUsersSecurityCacheAsync(await FindUserIdsByRoleIdsAsync(new List<int> { req.RoleId }));
    }

    // 软删 del_flag='2'
    public async Task DeleteAsync(List<int> roleIds, string operatorName)
    {
        var targets = await _db.Queryable<SysRole>().Where(r => roleIds.Contains(r.RoleId) && r.DelFlag == "0").ToListAsync();
        foreach (var role in targets) AssertNotSuperAdminRole(role);
        var affectedUserIds = await FindUserIdsByRoleIdsAsync(roleIds);
        await _db.Updateable<SysRole>()
            .SetColumns(r => new SysRole { DelFlag = "2", UpdateBy = operatorName, UpdateTime = TimeUtil.NowUtc })
            .Where(r => roleIds.Contains(r.RoleId)).ExecuteCommandAsync();
        await InvalidateUsersSecurityCacheAsync(affectedUserIds);
    }

    // 设 data_scope + 重建 sys_role_dept（按 deptIds，事务）
    // deptCheckStrictly=true 时只取最后一级（排除被其它选中部门当作祖先的部门），对齐 NestJS listByIdArrFilter
    public async Task UpdateDataScopeAsync(ReqDataScope req, string operatorName)
    {
        var exist = await GetByIdAsync(req.RoleId) ?? throw new ApiException("角色不存在或不属于当前租户");
        AssertNotSuperAdminRole(exist);
        await EnsureDeptIdsInTenantAsync(req.DeptIds);
        var deptIds = req.DeptCheckStrictly ? await FilterLeafDeptsAsync(req.DeptIds) : req.DeptIds;
        await _db.Ado.UseTranAsync(async () =>
        {
            await _db.Updateable<SysRole>()
                .SetColumns(r => new SysRole { DataScope = req.DataScope, UpdateBy = operatorName, UpdateTime = TimeUtil.NowUtc })
                .Where(r => r.RoleId == req.RoleId).ExecuteCommandAsync();
            await _db.Deleteable<RoleDeptsDept>().Where(rd => rd.RoleRoleId == req.RoleId).ExecuteCommandAsync();
            if (deptIds.Count > 0)
                await _db.Insertable(deptIds.Select(did => new RoleDeptsDept { RoleRoleId = req.RoleId, DeptDeptId = did }).ToList())
                    .ExecuteCommandAsync();
        });
        await InvalidateUsersSecurityCacheAsync(await FindUserIdsByRoleIdsAsync(new List<int> { req.RoleId }));
    }

    // 只取最后一级部门：del_flag='0' 且不存在另一选中部门以其为祖先（mpath 包含本 dept_id）
    private async Task<List<int>> FilterLeafDeptsAsync(List<int> deptIds)
    {
        if (deptIds.Count == 0) return deptIds;
        var inList = string.Join(",", deptIds);
        var sql = $"SELECT dept.dept_id FROM sys_dept dept WHERE dept.del_flag='0' AND dept.dept_id IN ({inList}) " +
                  $"AND NOT EXISTS (SELECT dept2.dept_id FROM sys_dept dept2 WHERE dept2.del_flag='0' " +
                  $"AND dept.dept_id != dept2.dept_id AND dept2.dept_id IN ({inList}) " +
                  $"AND CONCAT('.', dept2.mpath) LIKE CONCAT('%.', dept.dept_id, '.%'))";
        sql += TenantContext.SqlAnd("dept");
        return await _db.Ado.SqlQueryAsync<int>(sql);
    }

    // 更改角色状态
    public async Task ChangeStatusAsync(int roleId, string status, string operatorName)
    {
        var exist = await GetByIdAsync(roleId) ?? throw new ApiException("角色不存在或不属于当前租户");
        AssertNotSuperAdminRole(exist);
        await _db.Updateable<SysRole>()
            .SetColumns(r => new SysRole { Status = status, UpdateBy = operatorName, UpdateTime = TimeUtil.NowUtc })
            .Where(r => r.RoleId == roleId).ExecuteCommandAsync();
        await InvalidateUsersSecurityCacheAsync(await FindUserIdsByRoleIdsAsync(new List<int> { roleId }));
    }

    // 重建角色菜单关联（调用方在事务内已删旧记录）
    private async Task SetRoleMenus(int roleId, List<int> menuIds)
    {
        if (menuIds.Count > 0)
            await _db.Insertable(menuIds.Select(mid => new RoleMenusMenu { RoleRoleId = roleId, MenuMenuId = mid }).ToList())
                .ExecuteCommandAsync();
    }

    // ===== 角色授权用户 =====

    // 通过角色 id 分页查询该角色下的用户列表，或不存在的用户（reverse=true）
    // 对齐 NestJS allocatedListByRoleId -> userService.list(dto, roleId, reverse)，返回完整 User 实体 + 嵌套 dept
    public async Task<PageResult<SysUser>> AllocatedListByRoleIdAsync(ReqAllocatedList req, bool reverse)
    {
        _ = await GetByIdAsync(req.RoleId) ?? throw new ApiException("角色不存在或不属于当前租户");
        var where = " WHERE `user`.del_flag='0' ";
        var pars = new List<SugarParameter> { new("@rid", req.RoleId) };
        if (!string.IsNullOrEmpty(req.UserName)) { where += " AND `user`.user_name LIKE @un "; pars.Add(new("@un", "%" + req.UserName + "%")); }
        if (!string.IsNullOrEmpty(req.Phonenumber)) { where += " AND `user`.phonenumber LIKE @ph "; pars.Add(new("@ph", "%" + req.Phonenumber + "%")); }
        // 已分配：INNER JOIN 该角色（role.del_flag=0）；未分配：user_id NOT IN 该角色下用户子查询
        if (!reverse)
            where += " AND role.del_flag = '0' ";
        else
            where += " AND `user`.user_id NOT IN (SELECT u2.user_id FROM `sys_user` u2 " +
                     "LEFT JOIN sys_user_role ur2 ON ur2.user_id = u2.user_id WHERE ur2.role_id = @rid) ";
        where += QAdmin.Infrastructure.Tenant.TenantContext.SqlAnd("`user`"); // raw SQL 租户隔离

        var from = " FROM `sys_user` `user` " +
                   "INNER JOIN `sys_user` user2 ON `user`.create_by = user2.user_name " +
                   "LEFT JOIN sys_dept dept ON `user`.dept_dept_id = dept.dept_id ";
        if (!reverse)
            from += "INNER JOIN sys_user_role ur ON ur.user_id = `user`.user_id AND ur.role_id = @rid " +
                    "INNER JOIN sys_role role ON role.role_id = ur.role_id ";
        if (!reverse) where += QAdmin.Infrastructure.Tenant.TenantContext.SqlAnd("role");

        var total = Convert.ToInt64(await _db.Ado.GetScalarAsync(
            $"SELECT COUNT(DISTINCT `user`.user_id){from}{where}", pars));
        var rows = await _db.Ado.SqlQueryAsync<SysUser>(
            $"SELECT `user`.*{from}{where} GROUP BY `user`.user_id ORDER BY `user`.create_time ASC LIMIT {req.Offset},{req.Limit}", pars);

        // 装配嵌套部门名（同 user.service 嵌套 dept）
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

    // 取消角色下的用户（删 sys_user_role）
    public async Task CancelAsync(int roleId, List<int> userIds)
    {
        if (userIds.Count == 0) return;
        _ = await GetByIdAsync(roleId) ?? throw new ApiException("角色不存在或不属于当前租户");
        await AssertNotSuperAdminRoleIdAsync(roleId);
        await EnsureUserIdsInTenantAsync(userIds);
        await _db.Deleteable<UserRolesRole>()
            .Where(ur => ur.RoleRoleId == roleId && userIds.Contains(ur.UserUserId)).ExecuteCommandAsync();
        await InvalidateUsersSecurityCacheAsync(userIds);
    }

    // 给角色添加用户（INSERT IGNORE 幂等，重复授权不报错；联合主键去重）
    public async Task SelectAllAsync(int roleId, List<int> userIds)
    {
        if (userIds.Count == 0) return;
        _ = await GetByIdAsync(roleId) ?? throw new ApiException("角色不存在或不属于当前租户");
        await AssertNotSuperAdminRoleIdAsync(roleId);
        await EnsureUserIdsInTenantAsync(userIds);
        var values = string.Join(",", userIds.Select((_, i) => $"(@u{i},@rid)"));
        var pars = new List<SugarParameter> { new("@rid", roleId) };
        for (var i = 0; i < userIds.Count; i++) pars.Add(new($"@u{i}", userIds[i]));
        await _db.Ado.ExecuteCommandAsync($"INSERT IGNORE INTO sys_user_role (user_id, role_id) VALUES {values}", pars);
        await InvalidateUsersSecurityCacheAsync(userIds);
    }

    private async Task EnsureDeptIdsInTenantAsync(List<int> deptIds)
    {
        if (deptIds.Count == 0) return;
        var valid = await _db.Queryable<SysDept>().Where(d => deptIds.Contains(d.DeptId) && d.DelFlag == "0").Select(d => d.DeptId).ToListAsync();
        if (valid.Count != deptIds.Count) throw new ApiException("部门不存在或不属于当前租户");
    }

    private async Task EnsureUserIdsInTenantAsync(List<int> userIds)
    {
        if (userIds.Count == 0) return;
        var valid = await _db.Queryable<SysUser>().Where(u => userIds.Contains(u.UserId) && u.DelFlag == "0").Select(u => u.UserId).ToListAsync();
        if (valid.Count != userIds.Count) throw new ApiException("用户不存在或不属于当前租户");
    }

    // ===== 权限缓存失效（对齐 NestJS clearUserSessionCacheBatch + version bump）=====
    // 角色(菜单/数据范围/状态)或成员变更后，失效受影响用户登录态使新权限立即生效，不随旧会话 TTL 继续放行

    // 查这些角色下的所有用户 id
    private async Task<List<int>> FindUserIdsByRoleIdsAsync(List<int> roleIds)
    {
        if (roleIds.Count == 0) return new();
        return await _db.Ado.SqlQueryAsync<int>(
            "SELECT DISTINCT ur.user_id FROM sys_user_role ur WHERE ur.role_id IN (" +
            string.Join(",", roleIds) + ")");
    }

    private async Task InvalidateUsersSecurityCacheAsync(List<int> userIds)
    {
        foreach (var uid in userIds) await InvalidateSecurityCacheAsync(uid);
    }

    private async Task InvalidateSecurityCacheAsync(int uid)
    {
        var redis = _mux.GetDatabase();
        await redis.KeyDeleteAsync(RedisKeys.AdminOnline(uid));
        var server = _mux.GetServer(_mux.GetEndPoints()[0]);
        await foreach (var key in server.KeysAsync(pattern: RedisKeys.AdminOnlinePattern(uid)))
            await redis.KeyDeleteAsync(key);
        await redis.KeyDeleteAsync(new RedisKey[]
        {
            RedisKeys.AdminToken(uid), RedisKeys.AdminTokens(uid),
            RedisKeys.AdminPermissions(uid), RedisKeys.AdminRoleKeys(uid), RedisKeys.AdminRoles(uid),
            RedisKeys.AdminDeptId(uid), RedisKeys.AdminDeptName(uid),
        });
        await redis.StringIncrementAsync(RedisKeys.AdminVersion(uid));
    }
}
