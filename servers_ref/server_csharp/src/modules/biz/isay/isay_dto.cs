using System.ComponentModel.DataAnnotations;

using QAdmin.Common;

namespace QAdmin.Modules.Biz;

// 随言分页查询（status 精确 + keyword 模糊 content）
public sealed class ReqIsayList : PageQuery
{
    public string? Status { get; set; }
    public string? Keyword { get; set; }
}

// 新增/编辑随言（只改 content/status；createBy/updateBy 由 controller 注入当前用户名）
public sealed class ReqIsay
{
    public int Id { get; set; }
    [Required] public string Content { get; set; } = "";
    public string Status { get; set; } = "0";
}
