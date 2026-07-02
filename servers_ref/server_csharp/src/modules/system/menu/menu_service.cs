using SqlSugar;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Infrastructure.Redis;
using QAdmin.Infrastructure.Tenant;

namespace QAdmin.Modules.System;

public sealed class MenuService
{
    private readonly ISqlSugarClient _db;
    private readonly IConnectionMultiplexer _mux;
    public MenuService(ISqlSugarClient db, IConnectionMultiplexer mux) { _db = db; _mux = mux; }

    // 当前用户的前端路由树
    public async Task<List<RouterVo>> GetMenuListAsync(bool isAdmin, List<int> roleIds)
    {
        var q = _db.Queryable<SysMenu>()
            .Where(m => (m.MenuType == "M" || m.MenuType == "C") && m.Status == "0");
        if (!isAdmin)
        {
            if (roleIds.Count == 0) return new();
            q = q.Where(m => SqlFunc.Subqueryable<RoleMenusMenu>()
                .Where(rm => rm.MenuMenuId == m.MenuId && roleIds.Contains(rm.RoleRoleId)).Any());
        }
        var menus = await q.OrderBy(m => m.OrderNum).ToListAsync();
        if (!isAdmin) menus = menus.GroupBy(m => m.MenuId).Select(g => g.First()).ToList();
        // 排除祖先被停用的菜单（对齐 NestJS NOT EXISTS：mpath 路径上任一菜单 status=1 即剔除；自身停用已被上面 status='0' 滤除）
        var disabledIds = await _db.Queryable<SysMenu>().Where(m => m.Status == "1").Select(m => m.MenuId).ToListAsync();
        if (disabledIds.Count > 0)
            menus = menus.Where(m => !disabledIds.Any(id => ("." + (m.Mpath ?? "")).Contains("." + id + "."))).ToList();
        return RouterBuilder.Build(menus);
    }

    // 角色 → 去重权限标识
    public async Task<List<string>> GetAllPermissionsByRolesAsync(List<int> roleIds)
    {
        if (roleIds.Count == 0) return new();
        var perms = await _db.Queryable<SysMenu>()
            .Where(m => m.Status == "0" && m.Perms != null && m.Perms != "")
            .Where(m => SqlFunc.Subqueryable<RoleMenusMenu>()
                .Where(rm => rm.MenuMenuId == m.MenuId && roleIds.Contains(rm.RoleRoleId)).Any())
            .Select(m => m.Perms!)
            .ToListAsync();
        return perms.Distinct().ToList();
    }

    // ===== CRUD =====

    // 列表字段与排序对齐 NestJS menu.service.list（getRawMany，parentId=ifnull(parent_menu_id,0)）
    public async Task<List<object>> ListAsync(string? menuName, string? status)
    {
        var menus = await _db.Queryable<SysMenu>()
            .WhereIF(!string.IsNullOrEmpty(menuName), m => m.MenuName.Contains(menuName!))
            .WhereIF(!string.IsNullOrEmpty(status), m => m.Status == status)
            .OrderBy(m => m.OrderNum).OrderBy(m => m.CreateTime)
            .ToListAsync();
        return menus.Select(ToListVo).ToList();
    }

    // 排除自身及子树（对齐 NestJS outList：concat('.',mpath) not like '%.menuId.%'）
    public async Task<List<object>> ListExcludeAsync(int menuId)
    {
        var menus = await _db.Queryable<SysMenu>()
            .Where($"concat('.', mpath) not like '%.{menuId}.%'")
            .OrderBy(m => m.OrderNum).OrderBy(m => m.CreateTime)
            .ToListAsync();
        return menus.Select(ToListVo).ToList();
    }

    // 详情字段对齐 NestJS findRawById（含 isFrame/isCache/visible/path/query，parentId=ifnull）
    public async Task<object?> GetDetailAsync(int menuId)
    {
        var m = await _db.Queryable<SysMenu>().InSingleAsync(menuId);
        if (m == null) return null;
        return new
        {
            menuId = m.MenuId, createTime = m.CreateTime, menuName = m.MenuName, orderNum = m.OrderNum,
            status = m.Status, perms = m.Perms, icon = m.Icon, component = m.Component, menuType = m.MenuType,
            isFrame = m.IsFrame, isCache = m.IsCache, visible = m.Visible, path = m.Path, query = m.Query,
            parentId = m.ParentId ?? 0,
        };
    }

    private static object ToListVo(SysMenu m) => new
    {
        menuId = m.MenuId, createTime = m.CreateTime, menuName = m.MenuName, orderNum = m.OrderNum,
        status = m.Status, perms = m.Perms, icon = m.Icon, component = m.Component, menuType = m.MenuType,
        parentId = m.ParentId ?? 0,
    };

    // 菜单树（嵌套）：对齐 NestJS treeselect = handleTree + 租户套餐裁剪；前端 el-tree-select 读 id/label/children
    public async Task<List<object>> TreeselectAsync()
    {
        var menus = await _db.Queryable<SysMenu>().OrderBy(m => m.OrderNum).ToListAsync();
        var nodes = menus.Select(m => new TreeSelectNode
        {
            Id = m.MenuId, Label = m.MenuName, ParentId = m.ParentId ?? 0,
        }).ToList();
        var tree = BuildTree(nodes);
        // 租户管理员只见套餐内菜单（保留含套餐菜单的祖先）；系统租户/关闭多租户不裁剪
        var allowed = await CurrentTenantAllowedMenuIdsAsync();
        var result = allowed != null ? PruneTree(tree, allowed.ToHashSet()) : tree;
        return result.Cast<object>().ToList();
    }

    private sealed class TreeSelectNode
    {
        public int Id { get; set; }
        public string? Label { get; set; }
        public int ParentId { get; set; }
        public List<TreeSelectNode>? Children { get; set; }
    }

    // 按 parentId 组装嵌套树（根=parentId 不命中任何节点 id，含 parentId=0），对齐 NestJS handleTree
    private static List<TreeSelectNode> BuildTree(List<TreeSelectNode> nodes)
    {
        var byParent = nodes.GroupBy(n => n.ParentId).ToDictionary(g => g.Key, g => g.ToList());
        var ids = nodes.Select(n => n.Id).ToHashSet();
        void Attach(TreeSelectNode node)
        {
            if (byParent.TryGetValue(node.Id, out var kids))
            {
                node.Children = kids;
                foreach (var kid in kids) Attach(kid);
            }
        }
        var roots = nodes.Where(n => !ids.Contains(n.ParentId)).ToList();
        foreach (var root in roots) Attach(root);
        return roots;
    }

    // 按允许集裁剪：节点自身在集合内或有保留子节点则保留（对齐 NestJS pruneTree）
    private static List<TreeSelectNode> PruneTree(List<TreeSelectNode> nodes, HashSet<int> allowed)
    {
        var result = new List<TreeSelectNode>();
        foreach (var node in nodes)
        {
            var children = node.Children != null ? PruneTree(node.Children, allowed) : new List<TreeSelectNode>();
            if (allowed.Contains(node.Id) || children.Count > 0)
            {
                node.Children = children.Count > 0 ? children : null;
                result.Add(node);
            }
        }
        return result;
    }

    // 当前租户套餐可用菜单编号；系统租户(0)/忽略/关闭多租户返回 null=不限。
    // 就近读库（避免 MenuService 反向依赖 TenantService 成环），对齐 NestJS currentTenantAllowedMenuIds
    private async Task<List<int>?> CurrentTenantAllowedMenuIdsAsync()
    {
        if (TenantContext.IsIgnore || !TenantContext.Enabled) return null;
        var tenantId = TenantContext.CurrentTenantId;
        if (tenantId == 0) return null;
        var tenant = await _db.Queryable<SysTenant>().Where(t => t.TenantId == tenantId && t.DelFlag == "0").FirstAsync();
        if (tenant == null) return new();
        var pkg = await _db.Queryable<SysTenantPackage>().Where(p => p.PackageId == tenant.PackageId && p.DelFlag == "0").FirstAsync();
        return pkg?.MenuIds ?? new();
    }

    public async Task<object> RoleMenuTreeselectAsync(int roleId)
    {
        var menus = await TreeselectAsync();
        var checkedKeys = await GetCheckedKeysAsync(roleId);
        return new { menus, checkedKeys };
    }

    // 角色已分配菜单（getCheckedKeys）：父子联动(menuCheckStrictly)时剔除作为其他选中菜单祖先的父菜单，只回叶子（对齐 NestJS）
    private async Task<List<int>> GetCheckedKeysAsync(int roleId)
    {
        var sql = "SELECT menu.menu_id AS MenuId, menu.mpath AS Mpath, role.menu_check_strictly AS MenuCheckStrictly "
            + "FROM sys_menu menu "
            + "INNER JOIN sys_role_menu rm ON rm.menu_id = menu.menu_id "
            + "INNER JOIN sys_role role ON role.role_id = rm.role_id "
            + "WHERE rm.role_id = @roleId AND role.del_flag = 0";
        sql += TenantContext.SqlAnd("role");
        var pars = new List<SugarParameter> { new("@roleId", roleId) };
        var rows = await _db.Ado.SqlQueryAsync<CheckedMenuRow>(sql, pars);
        // 父子联动标记取自 join 的角色行（与 NestJS 一致，消除对 RoleService 的依赖）
        var strictly = rows.Count > 0 && rows[0].MenuCheckStrictly;
        if (strictly)
            rows = rows.Where(menu => !rows.Any(menuSub =>
                menu.MenuId != menuSub.MenuId
                && ("." + (menuSub.Mpath ?? "")).Contains("." + menu.MenuId + "."))).ToList();
        return rows.Select(menu => menu.MenuId).ToList();
    }

    private sealed class CheckedMenuRow
    {
        public int MenuId { get; set; }
        public string? Mpath { get; set; }
        public bool MenuCheckStrictly { get; set; }
    }

    public async Task<SysMenu?> GetByIdAsync(int menuId) =>
        await _db.Queryable<SysMenu>().InSingleAsync(menuId);

    public async Task CreateAsync(SysMenu menu, string operatorName)
    {
        menu.CreateBy = menu.UpdateBy = operatorName;
        menu.CreateTime = menu.UpdateTime = TimeUtil.NowUtc;
        var id = await _db.Insertable(menu).ExecuteReturnIdentityAsync();
        // 计算 mpath
        var parentMpath = "";
        if ((menu.ParentId ?? 0) > 0)
        {
            var parent = await GetByIdAsync(menu.ParentId!.Value);
            parentMpath = parent?.Mpath ?? "";
        }
        var mpath = parentMpath + id + ".";
        await _db.Updateable<SysMenu>().SetColumns(m => m.Mpath == mpath).Where(m => m.MenuId == id).ExecuteCommandAsync();
    }

    public async Task UpdateAsync(SysMenu menu, string operatorName)
    {
        var existing = await GetByIdAsync(menu.MenuId) ?? throw new ApiException("菜单不存在");
        var oldMpath = existing.Mpath ?? "";
        var parentMpath = "";
        if ((menu.ParentId ?? 0) > 0)
        {
            var parent = await GetByIdAsync(menu.ParentId!.Value) ?? throw new ApiException("父菜单不存在");
            parentMpath = parent.Mpath ?? "";
            // 禁止挂到自身或其子孙下（对齐 NestJS：('.'+parentMpath).includes('.'+menuId+'.')，自引用时父级 mpath 末尾即 '.menuId.' 故同样命中）
            if (("." + parentMpath).Contains("." + menu.MenuId + "."))
                throw new ApiException("不能将菜单挂载到自身或其子菜单下");
        }
        menu.UpdateBy = operatorName;
        menu.UpdateTime = TimeUtil.NowUtc;
        var newMpath = parentMpath + menu.MenuId + ".";
        // mpath 由下方按物化路径显式维护，不被实体批量更新的客户端入参覆盖
        await _db.Updateable(menu).IgnoreColumns(m => new { m.CreateTime, m.CreateBy, m.Mpath }).ExecuteCommandAsync();
        if (oldMpath != newMpath)
        {
            await _db.Updateable<SysMenu>().SetColumns(m => m.Mpath == newMpath).Where(m => m.MenuId == menu.MenuId).ExecuteCommandAsync();
            // 改父级时同步刷新所有子孙的 mpath 前缀（对齐 NestJS REPLACE）
            if (oldMpath.Length > 0)
            {
                var sql = "UPDATE sys_menu SET mpath = REPLACE(mpath, @old, @new) WHERE mpath LIKE @like AND menu_id != @id";
                var pars = new List<SugarParameter>
                {
                    new("@old", oldMpath),
                    new("@new", newMpath),
                    new("@like", oldMpath + "%"),
                    new("@id", menu.MenuId),
                };
                await _db.Ado.ExecuteCommandAsync(sql, pars);
            }
        }
        // 编辑菜单(perms/状态等)影响已分配该菜单的角色，失效相关用户登录态使新权限立即生效（对齐 NestJS menu.service）
        await InvalidateUsersSecurityCacheAsync(await FindUserIdsByMenuIdAsync(menu.MenuId));
    }

    public async Task DeleteAsync(int menuId)
    {
        var hasChild = await _db.Queryable<SysMenu>().Where(m => m.ParentId == menuId).AnyAsync();
        if (hasChild) throw new ApiException("该菜单下还存在其他菜单，无法删除");
        var affectedUserIds = await FindUserIdsByMenuIdAsync(menuId);
        await _db.Deleteable<RoleMenusMenu>().Where(rm => rm.MenuMenuId == menuId).ExecuteCommandAsync();
        await _db.Deleteable<SysMenu>().Where(m => m.MenuId == menuId).ExecuteCommandAsync();
        await InvalidateUsersSecurityCacheAsync(affectedUserIds);
    }

    // ===== 权限缓存失效（对齐 NestJS clearUserSessionCacheBatch + version bump）=====

    // 查持有该菜单的角色下的所有用户 id（含子树：菜单本身 + 所有后代；父菜单状态/层级变化会影响后代可见性，对齐 NestJS）
    private async Task<List<int>> FindUserIdsByMenuIdAsync(int menuId) =>
        await _db.Ado.SqlQueryAsync<int>(
            "SELECT DISTINCT ur.user_id FROM sys_menu m " +
            "INNER JOIN sys_role_menu rm ON rm.menu_id = m.menu_id " +
            "INNER JOIN sys_user_role ur ON ur.role_id = rm.role_id " +
            "WHERE m.menu_id = @mid OR concat('.', m.mpath) LIKE @like",
            new { mid = menuId, like = $"%.{menuId}.%" });

    private async Task InvalidateUsersSecurityCacheAsync(List<int> userIds)
    {
        var redis = _mux.GetDatabase();
        var server = _mux.GetServer(_mux.GetEndPoints()[0]);
        foreach (var uid in userIds)
        {
            await redis.KeyDeleteAsync(RedisKeys.AdminOnline(uid));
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
}
