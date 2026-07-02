using System.ComponentModel.DataAnnotations;

using QAdmin.Common;

namespace QAdmin.Modules.Biz;

// 导航分类/网站 DTO。权威：NestJS nav.dto.ts（校验规则逐字对齐：分类名 2-50、网站名 2-100、
// 描述 2-200、url 需合法 URL、颜色 #RRGGBB、categoryId 必填）。

// 新增分类（sort 缺省 0；createBy/updateBy 由 controller 注入当前用户名）
public sealed class ReqCreateCategory
{
    [Required] [StringLength(50, MinimumLength = 2)] public string Name { get; set; } = "";
    public int? Sort { get; set; }
    public string? Remark { get; set; }
}

// 编辑分类（仅合并非空字段）
public sealed class ReqUpdateCategory
{
    [StringLength(50, MinimumLength = 2)] public string? Name { get; set; }
    public int? Sort { get; set; }
    public string? Remark { get; set; }
}

// 新增网站（categoryId 必填，校验分类存在；sort 缺省 0）
public sealed class ReqCreateWebsite
{
    [Required] [StringLength(100, MinimumLength = 2)] public string Name { get; set; } = "";
    [StringLength(200, MinimumLength = 2)] public string? Description { get; set; }
    [Required] [Url] public string Url { get; set; } = "";
    [RegularExpression("^#[0-9A-Fa-f]{6}$")] public string? Color { get; set; }
    public int? Sort { get; set; }
    [Required] public int? CategoryId { get; set; }
    public string? Remark { get; set; }
}

// 编辑网站（仅合并非空字段；改 categoryId 时校验新分类存在）
public sealed class ReqUpdateWebsite
{
    [StringLength(100, MinimumLength = 2)] public string? Name { get; set; }
    [StringLength(200)] public string? Description { get; set; }
    [Url] public string? Url { get; set; }
    [RegularExpression("^#[0-9A-Fa-f]{6}$")] public string? Color { get; set; }
    public int? Sort { get; set; }
    public int? CategoryId { get; set; }
    public string? Remark { get; set; }
}

// 更新排序 body（type 在路径，sort 在 body）
public sealed class ReqUpdateSort
{
    public int Sort { get; set; }
}
