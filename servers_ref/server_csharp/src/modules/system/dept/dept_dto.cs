namespace QAdmin.Modules.System;

// 部门列表行（对齐 NestJS list/outList 的 getRawMany 选列）
public sealed class DeptListRow
{
    public int DeptId { get; set; }
    public DateTime? CreateTime { get; set; }
    public string DeptName { get; set; } = "";
    public int OrderNum { get; set; }
    public string Status { get; set; } = "";
    public int ParentId { get; set; }
}

// 部门详情行（对齐 NestJS findRawById 的 getRawOne 选列，多 leader/phone/email）
public sealed class DeptRawRow
{
    public int DeptId { get; set; }
    public DateTime? CreateTime { get; set; }
    public string DeptName { get; set; } = "";
    public int OrderNum { get; set; }
    public string Status { get; set; } = "";
    public string? Leader { get; set; }
    public string? Phone { get; set; }
    public string? Email { get; set; }
    public int ParentId { get; set; }
}

// 部门树节点（treeselect / roleDeptTreeselect 用，对齐 TreeDataDto: id/label/children）
public sealed class DeptTreeNode
{
    public int Id { get; set; }
    public string Label { get; set; } = "";
    public List<DeptTreeNode>? Children { get; set; }
}
