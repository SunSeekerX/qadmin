using SqlSugar;

namespace QAdmin.Entities;

// 短信发送日志（纯日志表，按约定不继承 BaseEntity，仅 create_time），表 sms_log
[SugarTable("sms_log")]
public class SmsLog
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "channel_id")]
    public int ChannelId { get; set; }

    [SugarColumn(ColumnName = "template_id")]
    public int TemplateId { get; set; }

    [SugarColumn(ColumnName = "template_code")]
    public string TemplateCode { get; set; } = "";

    [SugarColumn(ColumnName = "mobile")]
    public string Mobile { get; set; } = "";

    // 渲染后内容（可空）
    [SugarColumn(ColumnName = "content", IsNullable = true)]
    public string? Content { get; set; }

    // 参数 JSON（可空）
    [SugarColumn(ColumnName = "params", IsNullable = true)]
    public string? Params { get; set; }

    // 发送状态（0待发 1成功 2失败）
    [SugarColumn(ColumnName = "send_status")]
    public string SendStatus { get; set; } = "0";

    // 失败原因
    [SugarColumn(ColumnName = "error_msg")]
    public string ErrorMsg { get; set; } = "";

    [SugarColumn(ColumnName = "create_time")]
    public DateTime CreateTime { get; set; }
}
