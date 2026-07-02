using SqlSugar;

namespace QAdmin.Entities;

// API 访问日志（日志表，仅 create_time，不继承 BaseEntity），对应表 api_access_log
[SugarTable("api_access_log")]
public class ApiAccessLog
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "user_id")]
    public int UserId { get; set; }

    [SugarColumn(ColumnName = "request_method")]
    public string RequestMethod { get; set; } = "";

    [SugarColumn(ColumnName = "request_url")]
    public string RequestUrl { get; set; } = "";

    [SugarColumn(ColumnName = "request_params", IsNullable = true)]
    public string? RequestParams { get; set; }

    [SugarColumn(ColumnName = "user_ip")]
    public string UserIp { get; set; } = "";

    [SugarColumn(ColumnName = "user_agent")]
    public string UserAgent { get; set; } = "";

    [SugarColumn(ColumnName = "status")]
    public int Status { get; set; }

    [SugarColumn(ColumnName = "result_code")]
    public int ResultCode { get; set; }

    [SugarColumn(ColumnName = "result_msg")]
    public string ResultMsg { get; set; } = "";

    [SugarColumn(ColumnName = "duration")]
    public int Duration { get; set; }

    [SugarColumn(ColumnName = "create_time")]
    public DateTime CreateTime { get; set; }
}
