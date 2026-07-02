using System.Text.Json.Serialization;
using SqlSugar;

namespace QAdmin.Entities;

// 短信渠道，等价芋道 system_sms_channel（对齐 NestJS SmsChannel，表 sms_channel）
[SugarTable("sms_channel")]
public class SmsChannel : BaseEntity
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    // 短信签名
    [SugarColumn(ColumnName = "signature")]
    public string Signature { get; set; } = "";

    // 渠道编码（debug / http / aliyun / tencent 等）
    [SugarColumn(ColumnName = "code")]
    public string Code { get; set; } = "";

    // HTTP 渠道网关地址
    [SugarColumn(ColumnName = "api_url")]
    public string ApiUrl { get; set; } = "";

    // accessKey（凭据，出参不序列化，对齐 NestJS @Sensitive）
    [JsonIgnore]
    [SugarColumn(ColumnName = "api_key")]
    public string ApiKey { get; set; } = "";

    // accessSecret（凭据，出参不序列化，对齐 NestJS @Sensitive）
    [JsonIgnore]
    [SugarColumn(ColumnName = "api_secret")]
    public string ApiSecret { get; set; } = "";

    // 状态（0正常 1停用）
    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";
}
