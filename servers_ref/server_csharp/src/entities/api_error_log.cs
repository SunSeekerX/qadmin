using SqlSugar;

namespace QAdmin.Entities;

// API 错误日志（日志表，仅 create_time，不继承 BaseEntity），对应表 api_error_log
// 记录未捕获/服务端异常的堆栈
[SugarTable("api_error_log")]
public class ApiErrorLog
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

    [SugarColumn(ColumnName = "exception_name")]
    public string ExceptionName { get; set; } = "";

    [SugarColumn(ColumnName = "exception_message", IsNullable = true)]
    public string? ExceptionMessage { get; set; }

    [SugarColumn(ColumnName = "exception_stack_trace", IsNullable = true)]
    public string? ExceptionStackTrace { get; set; }

    // 处理状态（0未处理 1已处理 2已忽略）
    [SugarColumn(ColumnName = "process_status")]
    public string ProcessStatus { get; set; } = "0";

    [SugarColumn(ColumnName = "create_time")]
    public DateTime CreateTime { get; set; }
}
