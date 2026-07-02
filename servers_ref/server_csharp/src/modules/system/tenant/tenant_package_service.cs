using SqlSugar;
using QAdmin.Common;
using QAdmin.Entities;

namespace QAdmin.Modules.System;

// 租户套餐服务（对齐 NestJS TenantPackageService）
public sealed class TenantPackageService
{
    private readonly ISqlSugarClient _db;
    public TenantPackageService(ISqlSugarClient db) => _db = db;

    // 新增套餐
    public async Task AddPackageAsync(ReqAddPackage dto)
    {
        await ValidNameDuplicateAsync(dto.Name);
        var now = TimeUtil.NowUtc;
        var pkg = new SysTenantPackage
        {
            Name = dto.Name,
            Status = dto.Status,
            MenuIds = dto.MenuIds,
            Remark = dto.Remark,
            CreateTime = now,
            UpdateTime = now,
        };
        await _db.Insertable(pkg).ExecuteCommandAsync();
    }

    // 编辑套餐，菜单变化时级联更新该套餐下所有租户的角色权限
    public async Task UpdatePackageAsync(ReqUpdatePackage dto, Func<int, List<int>, Task>? onMenuChange = null)
    {
        var old = await FindByIdAsync(dto.PackageId) ?? throw new ApiException("套餐不存在");
        await ValidNameDuplicateAsync(dto.Name, dto.PackageId);
        // 对齐 NestJS：排序后 JSON 比对判断菜单是否变化
        var oldSorted = old.MenuIds.OrderBy(x => x).ToList();
        var newSorted = dto.MenuIds.OrderBy(x => x).ToList();
        var menuChanged = !oldSorted.SequenceEqual(newSorted);
        await _db.Updateable<SysTenantPackage>()
            .SetColumns(p => new SysTenantPackage
            {
                Name = dto.Name,
                Status = dto.Status,
                MenuIds = dto.MenuIds,
                Remark = dto.Remark,
                UpdateTime = TimeUtil.NowUtc,
            })
            .Where(p => p.PackageId == dto.PackageId).ExecuteCommandAsync();
        if (menuChanged && onMenuChange != null) await onMenuChange(dto.PackageId, dto.MenuIds);
    }

    // 分页查询套餐
    public async Task<PageResult<SysTenantPackage>> ListAsync(ReqPackageList dto)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<SysTenantPackage>()
            .Where(p => p.DelFlag == "0")
            .WhereIF(!string.IsNullOrEmpty(dto.Name), p => p.Name.Contains(dto.Name!))
            .WhereIF(!string.IsNullOrEmpty(dto.Status), p => p.Status == dto.Status)
            .OrderBy(p => p.CreateTime)
            .ToPageListAsync(dto.PageNum, dto.PageSize, total);
        return new PageResult<SysTenantPackage>(rows, total);
    }

    // 启用套餐列表（新增/编辑租户时下拉用）；对齐 NestJS select: packageId/name
    public async Task<List<object>> ListEnabledAsync()
    {
        var rows = await _db.Queryable<SysTenantPackage>()
            .Where(p => p.DelFlag == "0" && p.Status == "0")
            .OrderBy(p => p.CreateTime)
            .Select(p => new { packageId = p.PackageId, name = p.Name })
            .ToListAsync();
        return rows.Cast<object>().ToList();
    }

    // 通过 id 查询
    public async Task<SysTenantPackage?> FindByIdAsync(int packageId) =>
        await _db.Queryable<SysTenantPackage>().Where(p => p.PackageId == packageId && p.DelFlag == "0").FirstAsync();

    // 校验套餐合法（存在/未停用），返回套餐
    public async Task<SysTenantPackage> ValidPackageAsync(int packageId)
    {
        var pkg = await FindByIdAsync(packageId) ?? throw new ApiException("租户套餐不存在");
        if (pkg.Status == "1") throw new ApiException($"套餐【{pkg.Name}】已被停用");
        return pkg;
    }

    // 删除套餐：删除前校验无租户在用，防悬空 package_id（软删 del_flag='2'）
    public async Task DeleteAsync(List<int> packageIdArr, string updateBy, Func<int, Task<int>> countInUse)
    {
        foreach (var packageId in packageIdArr)
        {
            var used = await countInUse(packageId);
            if (used > 0)
            {
                var pkg = await FindByIdAsync(packageId);
                throw new ApiException($"套餐【{(pkg != null ? pkg.Name : packageId.ToString())}】仍被 {used} 个租户使用，无法删除");
            }
        }
        await _db.Updateable<SysTenantPackage>()
            .SetColumns(p => new SysTenantPackage { DelFlag = "2", UpdateBy = updateBy, UpdateTime = TimeUtil.NowUtc })
            .Where(p => packageIdArr.Contains(p.PackageId)).ExecuteCommandAsync();
    }

    private async Task ValidNameDuplicateAsync(string name, int? excludeId = null)
    {
        var exist = await _db.Queryable<SysTenantPackage>().Where(p => p.Name == name && p.DelFlag == "0").FirstAsync();
        if (exist != null && exist.PackageId != excludeId) throw new ApiException("套餐名已存在，请更换");
    }
}
