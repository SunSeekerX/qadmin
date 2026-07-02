using SqlSugar;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Infrastructure.Tenant;

namespace QAdmin.Modules.System;

// 部门服务（行为对齐 NestJS dept.service.ts）
public sealed class DeptService
{
    private readonly ISqlSugarClient _db;
    public DeptService(ISqlSugarClient db) => _db = db;

    // 列表：del_flag='0'，可选 deptName(like)/status；选列 deptId/createTime/deptName/orderNum/status/parentId(=ifnull(parent_dept_id,0))；order orderNum ASC, createTime ASC
    public async Task<List<DeptListRow>> ListAsync(string? deptName, string? status)
    {
        return await _db.Queryable<SysDept>()
            .Where(d => d.DelFlag == "0")
            .WhereIF(!string.IsNullOrEmpty(deptName), d => d.DeptName.Contains(deptName!))
            .WhereIF(!string.IsNullOrEmpty(status), d => d.Status == status)
            .OrderBy(d => d.OrderNum, OrderByType.Asc)
            .OrderBy(d => d.CreateTime, OrderByType.Asc)
            .Select(d => new DeptListRow
            {
                DeptId = d.DeptId,
                CreateTime = d.CreateTime,
                DeptName = d.DeptName,
                OrderNum = d.OrderNum,
                Status = d.Status,
                ParentId = d.ParentDeptId ?? 0,
            })
            .ToListAsync();
    }

    // 通过 id 查询原始数据（findRawById）：del_flag=0 且 deptId 命中；选列含 leader/phone/email
    public async Task<DeptRawRow?> FindRawByIdAsync(int deptId)
    {
        return await _db.Queryable<SysDept>()
            .Where(d => d.DelFlag == "0")
            .Where(d => d.DeptId == deptId)
            .Select(d => new DeptRawRow
            {
                DeptId = d.DeptId,
                CreateTime = d.CreateTime,
                DeptName = d.DeptName,
                OrderNum = d.OrderNum,
                Status = d.Status,
                Leader = d.Leader,
                Phone = d.Phone,
                Email = d.Email,
                ParentId = d.ParentDeptId ?? 0,
            })
            .FirstAsync();
    }

    // 排除自身及子树（outList）：del_flag=0 且 concat('.',mpath) not like '%.deptId.%'；选列同 list
    public async Task<List<DeptListRow>> ListExcludeAsync(int deptId)
    {
        var needle = "." + deptId + ".";
        return await _db.Queryable<SysDept>()
            .Where(d => d.DelFlag == "0")
            .Where(d => !SqlFunc.Contains("." + d.Mpath, needle))
            .Select(d => new DeptListRow
            {
                DeptId = d.DeptId,
                CreateTime = d.CreateTime,
                DeptName = d.DeptName,
                OrderNum = d.OrderNum,
                Status = d.Status,
                ParentId = d.ParentDeptId ?? 0,
            })
            .ToListAsync();
    }

    // 部门树（带数据权限，treeselectByOrg）：select id/label/parentId(raw)，inner join user on create_by=user_name，del_flag=0，可拼 dataScope；handleTree 构树
    public async Task<List<DeptTreeNode>> TreeselectByOrgAsync(string dataScope)
    {
        var sql = "SELECT dept.dept_id AS DeptId, dept.dept_name AS DeptName, dept.parent_dept_id AS ParentDeptId "
            + "FROM sys_dept dept INNER JOIN sys_user user ON dept.create_by = user.user_name WHERE dept.del_flag = 0";
        sql += TenantContext.SqlAnd("dept");
        if (!string.IsNullOrEmpty(dataScope)) sql += " AND " + dataScope;
        var rows = await _db.Ado.SqlQueryAsync<TreeRow>(sql);
        return HandleTree(rows);
    }

    // 部门树（无数据权限，treeselect）：select id/label/parentId(raw)，del_flag=0；handleTree 构树
    public async Task<List<DeptTreeNode>> TreeselectAsync()
    {
        var rows = await _db.Queryable<SysDept>()
            .Where(d => d.DelFlag == "0")
            .Select(d => new TreeRow
            {
                DeptId = d.DeptId,
                DeptName = d.DeptName,
                ParentDeptId = d.ParentDeptId,
            })
            .ToListAsync();
        return HandleTree(rows);
    }

    // 角色已选数据权限部门（getCheckedKeys）：dept join role(sys_role_dept) where role.roleId=roleId and dept.del_flag=0 and role.del_flag=0，返回 deptId 数组
    public async Task<List<int>> GetCheckedKeysAsync(int roleId)
    {
        var sql = "SELECT dept.dept_id AS deptId FROM sys_dept dept "
            + "INNER JOIN sys_role_dept rd ON rd.dept_id = dept.dept_id "
            + "INNER JOIN sys_role role ON role.role_id = rd.role_id "
            + "WHERE role.role_id = @roleId AND dept.del_flag = 0 AND role.del_flag = 0";
        sql += TenantContext.SqlAnd("dept");
        sql += TenantContext.SqlAnd("role");
        var pars = new List<SugarParameter> { new("@roleId", roleId) };
        return await _db.Ado.SqlQueryAsync<int>(sql, pars);
    }

    // 通过 parentId 查询其所有孩子（findChildsByParentId）：del_flag=0 且 parent_dept_id=parentId
    public async Task<List<SysDept>> FindChildsByParentIdAsync(int parentId)
    {
        return await _db.Queryable<SysDept>()
            .Where(d => d.DelFlag == "0")
            .Where(d => d.ParentDeptId == parentId)
            .ToListAsync();
    }

    // 通过 id 查询实体（findById）
    public async Task<SysDept?> FindByIdAsync(int deptId)
        => await _db.Queryable<SysDept>().Where(d => d.DeptId == deptId).FirstAsync();

    // 新增或编辑部门（addOrUpdate）：有 parentId 取父级 mpath，按 TypeORM 物化路径维护 mpath
    public async Task AddOrUpdateAsync(SysDept dept, int parentId)
    {
        var parentMpath = "";
        if (parentId > 0)
        {
            var parent = await FindByIdAsync(parentId) ?? throw new ApiException("部门不存在或不属于当前租户");
            parentMpath = parent.Mpath ?? "";
        }
        dept.ParentDeptId = parentId > 0 ? parentId : null;

        if (dept.DeptId > 0)
        {
            var exist = await FindByIdAsync(dept.DeptId) ?? throw new ApiException("部门不存在或不属于当前租户");
            var oldMpath = exist.Mpath ?? "";
            dept.UpdateTime = TimeUtil.NowUtc;
            await _db.Updateable<SysDept>()
                .SetColumns(d => new SysDept
                {
                    DeptName = dept.DeptName,
                    ParentDeptId = dept.ParentDeptId,
                    OrderNum = dept.OrderNum,
                    Leader = dept.Leader,
                    Phone = dept.Phone,
                    Email = dept.Email,
                    Status = dept.Status,
                    UpdateBy = dept.UpdateBy,
                    UpdateTime = dept.UpdateTime,
                })
                .Where(d => d.DeptId == dept.DeptId)
                .ExecuteCommandAsync();
            var newMpath = parentMpath + dept.DeptId + ".";
            if (oldMpath != newMpath)
            {
                await _db.Updateable<SysDept>().SetColumns(d => d.Mpath == newMpath).Where(d => d.DeptId == dept.DeptId).ExecuteCommandAsync();
                if (oldMpath.Length > 0)
                {
                    var sql = "UPDATE sys_dept SET mpath = REPLACE(mpath, @old, @new) WHERE mpath LIKE @like AND dept_id != @id";
                    sql += TenantContext.SqlAnd("dept");
                    var pars = new List<SugarParameter>
                    {
                        new("@old", oldMpath),
                        new("@new", newMpath),
                        new("@like", oldMpath + "%"),
                        new("@id", dept.DeptId),
                    };
                    await _db.Ado.ExecuteCommandAsync(sql, pars);
                }
            }
        }
        else
        {
            dept.DelFlag = "0";
            dept.CreateTime = dept.UpdateTime = TimeUtil.NowUtc;
            var id = await _db.Insertable(dept).ExecuteReturnIdentityAsync();
            var mpath = parentMpath + id + ".";
            await _db.Updateable<SysDept>().SetColumns(d => d.Mpath == mpath).Where(d => d.DeptId == id).ExecuteCommandAsync();
        }
    }

    // 删除部门（软删，delFlag='2'）
    public async Task DeleteAsync(int deptId, string userName)
    {
        await _db.Updateable<SysDept>()
            .SetColumns(d => new SysDept { DelFlag = "2", UpdateBy = userName })
            .Where(d => d.DeptId == deptId)
            .ExecuteCommandAsync();
    }

    // ===== 内部 =====

    private sealed class TreeRow
    {
        public int DeptId { get; set; }
        public string DeptName { get; set; } = "";
        public int? ParentDeptId { get; set; }
    }

    // 复刻 NestJS SharedService.handleTree：根 = parentId 在节点集合中无对应项的节点
    private static List<DeptTreeNode> HandleTree(List<TreeRow> rows)
    {
        var childrenMap = new Dictionary<int, List<DeptTreeNode>>();
        var nodeIds = new HashSet<int>();
        var nodeById = new Dictionary<int, DeptTreeNode>();
        foreach (var r in rows)
        {
            nodeIds.Add(r.DeptId);
            nodeById[r.DeptId] = new DeptTreeNode { Id = r.DeptId, Label = r.DeptName };
        }
        foreach (var r in rows)
        {
            var pid = r.ParentDeptId ?? 0;
            if (!childrenMap.TryGetValue(pid, out var bucket))
            {
                bucket = new List<DeptTreeNode>();
                childrenMap[pid] = bucket;
            }
            bucket.Add(nodeById[r.DeptId]);
        }
        var tree = new List<DeptTreeNode>();
        foreach (var r in rows)
        {
            var pid = r.ParentDeptId ?? 0;
            if (!nodeIds.Contains(pid)) tree.Add(nodeById[r.DeptId]);
        }
        foreach (var t in tree) AdaptChildren(t, childrenMap);
        return tree;
    }

    private static void AdaptChildren(DeptTreeNode node, Dictionary<int, List<DeptTreeNode>> childrenMap)
    {
        if (childrenMap.TryGetValue(node.Id, out var kids))
        {
            node.Children = kids;
            foreach (var c in kids) AdaptChildren(c, childrenMap);
        }
    }
}
