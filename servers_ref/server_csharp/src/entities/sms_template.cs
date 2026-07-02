using SqlSugar;

namespace QAdmin.Entities;

// 短信模板，等价芋道 system_sms_template（对齐 NestJS SmsTemplate，程序关联 channel_id，表 sms_template）
[SugarTable("sms_template")]
public class SmsTemplate : BaseEntity
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    // 模板编码（业务发送时按此查找）
    [SugarColumn(ColumnName = "code")]
    public string Code { get; set; } = "";

    // 模板名
    [SugarColumn(ColumnName = "name")]
    public string Name { get; set; } = "";

    // 模板内容（支持 {param} 占位）
    [SugarColumn(ColumnName = "content")]
    public string Content { get; set; } = "";

    // 渠道侧模板ID
    [SugarColumn(ColumnName = "api_template_id")]
    public string ApiTemplateId { get; set; } = "";

    // 所属渠道编号
    [SugarColumn(ColumnName = "channel_id")]
    public int ChannelId { get; set; }

    // 状态（0正常 1停用）
    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";
}
