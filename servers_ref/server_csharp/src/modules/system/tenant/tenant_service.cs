using SqlSugar;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Modules.Login;

namespace QAdmin.Modules.System;

// 租户服务（对齐 NestJS TenantService）
public sealed class TenantService
{
    private readonly ISqlSugarClient _db;
    private readonly TenantPackageService _packageService;
    private readonly ConfigService _configService;
    private readonly CaptchaService _captcha;

    public TenantService(ISqlSugarClient db, TenantPackageService packageService,
        ConfigService configService, CaptchaService captcha)
    {
        _db = db;
        _packageService = packageService;
        _configService = configService;
        _captcha = captcha;
    }

    // 校验租户合法（存在/未停用/未过期），供 Guard、登录复用
    public async Task ValidTenantAsync(int tenantId)
    {
        // 系统租户（平台超管）始终合法
        if (tenantId == SysTenant.PackageIdSystem) return;
        var tenant = await _db.Queryable<SysTenant>().Where(t => t.TenantId == tenantId && t.DelFlag == "0").FirstAsync();
        if (tenant == null) throw BizErrors.BizError("TENANT_NOT_EXIST");
        if (tenant.Status == "1") throw BizErrors.BizError("TENANT_DISABLED", new Dictionary<string, string> { ["name"] = tenant.Name });
        if (tenant.ExpireTime != null && tenant.ExpireTime.Value < TimeUtil.NowUtc)
            throw BizErrors.BizError("TENANT_EXPIRED", new Dictionary<string, string> { ["name"] = tenant.Name });
    }

    // 启用租户列表（登录页下拉，公开）；对齐 NestJS select: tenantId/name，create_time 升序
    public async Task<List<object>> GetSimpleListAsync()
    {
        var rows = await _db.Queryable<SysTenant>()
            .Where(t => t.DelFlag == "0" && t.Status == "0")
            .OrderBy(t => t.CreateTime)
            .Select(t => new { tenantId = t.TenantId, name = t.Name })
            .ToListAsync();
        return rows.Cast<object>().ToList();
    }

    // 按绑定域名查启用租户编号（登录页按域名自动定位，公开）
    public async Task<int?> GetTenantIdByWebsiteAsync(string? website)
    {
        if (string.IsNullOrEmpty(website)) return null;
        return await _db.Queryable<SysTenant>()
            .Where(t => t.Website == website && t.DelFlag == "0" && t.Status == "0")
            .OrderBy(t => t.TenantId)
            .Select(t => (int?)t.TenantId).FirstAsync();
    }

    // 按租户名查启用租户编号（登录页按名取号，公开）
    public async Task<int?> GetTenantIdByNameAsync(string? name)
    {
        if (string.IsNullOrEmpty(name)) return null;
        return await _db.Queryable<SysTenant>()
            .Where(t => t.Name == name && t.DelFlag == "0" && t.Status == "0")
            .Select(t => (int?)t.TenantId).FirstAsync();
    }

    // 全部启用租户编号（定时任务按租户遍历用）
    public async Task<List<int>> GetTenantIdListAsync()
    {
        return await _db.Queryable<SysTenant>()
            .Where(t => t.DelFlag == "0" && t.Status == "0")
            .Select(t => t.TenantId).ToListAsync();
    }

    // 某租户套餐可用菜单编号；系统租户(0)返回 null 表示不受套餐限制
    public async Task<List<int>?> GetTenantAllowedMenuIdsAsync(int tenantId)
    {
        if (tenantId == 0) return null;
        var tenant = await _db.Queryable<SysTenant>().Where(t => t.TenantId == tenantId && t.DelFlag == "0").FirstAsync();
        if (tenant == null) return new();
        var pkg = await _packageService.FindByIdAsync(tenant.PackageId);
        return pkg != null ? pkg.MenuIds : new();
    }

    // 租户自助注册：受系统配置开关与默认套餐控制，复用 createTenant 建租户+管理员（公开）
    public async Task<int> RegisterTenantAsync(ReqRegisterTenant dto)
    {
        var enabled = await _configService.LazyFindByConfigKeyAsync("tenant_register_enabled");
        if (enabled != "true" && enabled != "1" && enabled != "Y") throw new ApiException("租户注册未开放");
        // 防滥用：自助注册必须通过图形验证码（uuid+code），配合控制器层限流
        if (!await _captcha.VerifyAsync(dto.Uuid, dto.Code)) throw BizErrors.BizError("CAPTCHA_ERROR");
        var packageIdStr = await _configService.LazyFindByConfigKeyAsync("tenant_register_package_id");
        if (string.IsNullOrEmpty(packageIdStr) || !int.TryParse(packageIdStr, out var packageId) || packageId <= 0)
            throw new ApiException("租户注册套餐未配置");
        var addDto = new ReqAddTenant
        {
            Name = dto.Name,
            ContactName = dto.ContactName ?? "",
            ContactMobile = dto.ContactMobile ?? "",
            Website = "",
            Status = "0",
            PackageId = packageId,
            ExpireTime = null,
            AccountCount = 0,
            Username = dto.Username,
            Password = dto.Password,
        };
        return await CreateTenantAsync(addDto, "register");
    }

    // 新增租户：建租户 → 建管理员角色 + 管理员用户 → 回填 contactUserId（事务）
    public async Task<int> CreateTenantAsync(ReqAddTenant dto, string createBy)
    {
        await ValidNameDuplicateAsync(dto.Name);
        await ValidWebsiteDuplicateAsync(dto.Website);
        var pkg = await _packageService.ValidPackageAsync(dto.PackageId);

        var tenantId = 0;
        await _db.Ado.UseTranAsync(async () =>
        {
            var now = TimeUtil.NowUtc;
            // 1. 建租户记录
            var tenant = new SysTenant
            {
                Name = dto.Name,
                ContactName = dto.ContactName,
                ContactMobile = dto.ContactMobile,
                Website = string.IsNullOrEmpty(dto.Website) ? null : dto.Website,
                Status = string.IsNullOrEmpty(dto.Status) ? "0" : dto.Status,
                PackageId = dto.PackageId,
                ExpireTime = dto.ExpireTime,
                AccountCount = dto.AccountCount,
                CreateBy = createBy,
                UpdateBy = createBy,
                CreateTime = now,
                UpdateTime = now,
            };
            tenantId = await _db.Insertable(tenant).ExecuteReturnIdentityAsync();

            // 2. 在新租户范围内建管理员角色 + 用户（显式写 tenant_id）
            // 用 tenant_admin 而非 admin：admin 在登录态会被授予 *:*:* 全局旁路，
            // 租户管理员的权限必须由套餐菜单计算，限定在本租户可用范围内
            var role = new SysRole
            {
                TenantId = tenantId,
                RoleName = "租户管理员",
                RoleKey = "tenant_admin",
                RoleSort = 0,
                DataScope = "1",
                MenuCheckStrictly = true,
                DeptCheckStrictly = true,
                Status = "0",
                DelFlag = "0",
                Remark = "系统自动生成",
                CreateBy = createBy,
                UpdateBy = createBy,
                CreateTime = now,
                UpdateTime = now,
            };
            var roleId = await _db.Insertable(role).ExecuteReturnIdentityAsync();
            await SetRoleMenusAsync(roleId, pkg.MenuIds);

            var (hash, salt) = CryptoUtil.HashPassword(dto.Password);
            var user = new SysUser
            {
                TenantId = tenantId,
                UserName = dto.Username,
                NickName = dto.Username,
                Password = hash,
                Salt = salt,
                Status = "0",
                DelFlag = "0",
                CreateBy = createBy,
                UpdateBy = createBy,
                CreateTime = now,
                UpdateTime = now,
            };
            var userId = await _db.Insertable(user).ExecuteReturnIdentityAsync();
            await _db.Insertable(new UserRolesRole { UserUserId = userId, RoleRoleId = roleId }).ExecuteCommandAsync();

            // 3. 回填租户管理员用户编号
            await _db.Updateable<SysTenant>()
                .SetColumns(t => new SysTenant { ContactUserId = userId, UpdateTime = TimeUtil.NowUtc })
                .Where(t => t.TenantId == tenantId).ExecuteCommandAsync();
        });
        return tenantId;
    }

    // 编辑租户；套餐变化时级联更新该租户角色权限
    public async Task UpdateTenantAsync(ReqUpdateTenant dto, string updateBy)
    {
        var old = await _db.Queryable<SysTenant>().Where(t => t.TenantId == dto.TenantId && t.DelFlag == "0").FirstAsync();
        if (old == null) throw new ApiException("租户不存在");
        if (old.PackageId == SysTenant.PackageIdSystem) throw new ApiException("系统租户不允许修改");
        await ValidNameDuplicateAsync(dto.Name, dto.TenantId);
        await ValidWebsiteDuplicateAsync(dto.Website, dto.TenantId);
        var pkg = await _packageService.ValidPackageAsync(dto.PackageId);
        await _db.Updateable<SysTenant>()
            .SetColumns(t => new SysTenant
            {
                Name = dto.Name,
                ContactName = dto.ContactName,
                ContactMobile = dto.ContactMobile,
                Website = string.IsNullOrEmpty(dto.Website) ? null : dto.Website,
                Status = dto.Status,
                PackageId = dto.PackageId,
                ExpireTime = dto.ExpireTime,
                AccountCount = dto.AccountCount,
                UpdateBy = updateBy,
                UpdateTime = TimeUtil.NowUtc,
            })
            .Where(t => t.TenantId == dto.TenantId).ExecuteCommandAsync();
        if (old.PackageId != dto.PackageId) await UpdateTenantRoleMenuAsync(dto.TenantId, pkg.MenuIds);
    }

    // 删除租户（系统租户禁删，软删 del_flag='2'）
    public async Task DeleteTenantAsync(List<int> tenantIdArr, string updateBy)
    {
        foreach (var tenantId in tenantIdArr)
        {
            var tenant = await _db.Queryable<SysTenant>().Where(t => t.TenantId == tenantId && t.DelFlag == "0").FirstAsync();
            if (tenant != null && tenant.PackageId == SysTenant.PackageIdSystem) throw new ApiException("系统租户不允许删除");
        }
        await _db.Updateable<SysTenant>()
            .SetColumns(t => new SysTenant { DelFlag = "2", UpdateBy = updateBy, UpdateTime = TimeUtil.NowUtc })
            .Where(t => tenantIdArr.Contains(t.TenantId)).ExecuteCommandAsync();
    }

    // 套餐菜单变更时级联更新某租户的角色权限：管理员角色替换为套餐菜单，其他角色取交集
    public async Task UpdateTenantRoleMenuAsync(int tenantId, List<int> menuIds)
    {
        var roles = await _db.Queryable<SysRole>().Where(r => r.TenantId == tenantId && r.DelFlag == "0").ToListAsync();
        foreach (var role in roles)
        {
            List<int> targetMenuIds;
            if (role.RoleKey == "tenant_admin")
            {
                targetMenuIds = menuIds;
            }
            else
            {
                var current = await _db.Queryable<RoleMenusMenu>().Where(rm => rm.RoleRoleId == role.RoleId)
                    .Select(rm => rm.MenuMenuId).ToListAsync();
                targetMenuIds = current.Where(menuIds.Contains).ToList();
            }
            await _db.Deleteable<RoleMenusMenu>().Where(rm => rm.RoleRoleId == role.RoleId).ExecuteCommandAsync();
            await SetRoleMenusAsync(role.RoleId, targetMenuIds);
            await _db.Updateable<SysRole>()
                .SetColumns(r => new SysRole { UpdateTime = TimeUtil.NowUtc })
                .Where(r => r.RoleId == role.RoleId).ExecuteCommandAsync();
        }
    }

    // 套餐菜单变更入口，供 package service 级联调用：更新所有用该套餐的租户
    public async Task OnPackageMenuChangeAsync(int packageId, List<int> menuIds)
    {
        var tenants = await _db.Queryable<SysTenant>().Where(t => t.PackageId == packageId && t.DelFlag == "0").ToListAsync();
        foreach (var tenant in tenants) await UpdateTenantRoleMenuAsync(tenant.TenantId, menuIds);
    }

    // 统计仍在使用某套餐的租户数（删除套餐前校验，防悬空 package_id）
    public async Task<int> CountByPackageIdAsync(int packageId) =>
        await _db.Queryable<SysTenant>().Where(t => t.PackageId == packageId && t.DelFlag == "0").CountAsync();

    // 分页查询租户
    public async Task<PageResult<SysTenant>> ListAsync(ReqTenantList dto)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<SysTenant>()
            .Where(t => t.DelFlag == "0")
            .WhereIF(!string.IsNullOrEmpty(dto.Name), t => t.Name.Contains(dto.Name!))
            .WhereIF(!string.IsNullOrEmpty(dto.Status), t => t.Status == dto.Status)
            .OrderBy(t => t.CreateTime)
            .ToPageListAsync(dto.PageNum, dto.PageSize, total);
        return new PageResult<SysTenant>(rows, total);
    }

    // 通过 id 查询
    public async Task<SysTenant?> FindByIdAsync(int tenantId) =>
        await _db.Queryable<SysTenant>().Where(t => t.TenantId == tenantId && t.DelFlag == "0").FirstAsync();

    // 重建角色菜单关联（仅插入实际存在的菜单，对齐 NestJS listByIdArr 的 In 过滤）
    private async Task SetRoleMenusAsync(int roleId, List<int> menuIds)
    {
        if (menuIds.Count == 0) return;
        var validIds = await _db.Queryable<SysMenu>().Where(m => menuIds.Contains(m.MenuId)).Select(m => m.MenuId).ToListAsync();
        if (validIds.Count == 0) return;
        await _db.Insertable(validIds.Select(mid => new RoleMenusMenu { RoleRoleId = roleId, MenuMenuId = mid }).ToList())
            .ExecuteCommandAsync();
    }

    private async Task ValidNameDuplicateAsync(string name, int? excludeId = null)
    {
        var exist = await _db.Queryable<SysTenant>().Where(t => t.Name == name && t.DelFlag == "0").FirstAsync();
        if (exist != null && exist.TenantId != excludeId) throw new ApiException("租户名已存在，请更换");
    }

    // 校验绑定域名唯一（空域名不参与，允许多租户不绑定）
    private async Task ValidWebsiteDuplicateAsync(string? website, int? excludeId = null)
    {
        if (string.IsNullOrEmpty(website)) return;
        var exist = await _db.Queryable<SysTenant>().Where(t => t.Website == website && t.DelFlag == "0").FirstAsync();
        if (exist != null && exist.TenantId != excludeId) throw new ApiException("该域名已被其他租户绑定，请更换");
    }
}
