using System.ComponentModel.DataAnnotations;

using QAdmin.Common;

namespace QAdmin.Modules.System;

// 分页查询岗位
public sealed class ReqPostList : PageQuery
{
    public string? PostCode { get; set; }
    public string? PostName { get; set; }
    public string? Status { get; set; }
}

// 新增/编辑岗位（postId 为 0 视为新增）
public sealed class ReqSavePost
{
    public int PostId { get; set; }
    // 对齐 NestJS SysPost：postCode/postName 必填；postName 禁含 <script（@Matches(/^(?!.*<script)/i)）
    [Required] [MaxLength(64)] public string PostCode { get; set; } = "";
    [Required] [MaxLength(50)] [RegularExpression("(?i)^(?!.*<script).*$")] public string PostName { get; set; } = "";
    public int PostSort { get; set; }
    public string Status { get; set; } = "0";
    public string Remark { get; set; } = "";
}

// 列表行：对齐 NestJS list 的 select（postId/postCode/postName/createTime/postSort/status/createBy/remark）
public sealed class PostListRow
{
    public int PostId { get; set; }
    public string PostCode { get; set; } = "";
    public string PostName { get; set; } = "";
    public DateTime CreateTime { get; set; }
    public int PostSort { get; set; }
    public string Status { get; set; } = "0";
    public string? CreateBy { get; set; }
    public string Remark { get; set; } = "";
}
