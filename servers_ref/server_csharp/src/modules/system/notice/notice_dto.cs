using System.ComponentModel.DataAnnotations;

using QAdmin.Common;

namespace QAdmin.Modules.System;

// 新增/编辑公告（noticeId=0 视为新增，对齐 NestJS ReqAddNoticeDto / @Body Notice）
public sealed class ReqSaveNotice
{
    public int NoticeId { get; set; }
    [Required] [MaxLength(50)] public string NoticeTitle { get; set; } = "";
    [Required] public string NoticeType { get; set; } = "";
    public string? NoticeContent { get; set; }
    public string Status { get; set; } = "0";
    public string Remark { get; set; } = "";
}

// 分页查询公告（noticeTitle/createBy 模糊，noticeType 精确）
public sealed class ReqNoticeList : PageQuery
{
    public string? NoticeTitle { get; set; }
    public string? CreateBy { get; set; }
    public string? NoticeType { get; set; }
}

// 列表行：对齐 NestJS select(noticeId,noticeTitle,createBy,createTime,noticeType,status)
public sealed class NoticeListRow
{
    public int NoticeId { get; set; }
    public string NoticeTitle { get; set; } = "";
    public string? CreateBy { get; set; }
    public DateTime CreateTime { get; set; }
    public string NoticeType { get; set; } = "";
    public string Status { get; set; } = "0";
}
