using SqlSugar;

namespace QAdmin.Entities;

// 定时任务，对应表 sys_job
[SugarTable("sys_job")]
public class Job : BaseEntity
{
    [SugarColumn(ColumnName = "job_id", IsPrimaryKey = true, IsIdentity = true)]
    public int JobId { get; set; }

    [SugarColumn(ColumnName = "job_name")]
    public string JobName { get; set; } = "";

    [SugarColumn(ColumnName = "job_group")]
    public string JobGroup { get; set; } = "DEFAULT";

    [SugarColumn(ColumnName = "invoke_target", IsNullable = true)]
    public string? InvokeTarget { get; set; }

    [SugarColumn(ColumnName = "cron_expression")]
    public string CronExpression { get; set; } = "";

    [SugarColumn(ColumnName = "misfire_policy")]
    public string MisfirePolicy { get; set; } = "3";

    [SugarColumn(ColumnName = "concurrent")]
    public string Concurrent { get; set; } = "1";

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";

    [SugarColumn(ColumnName = "tenant_scope")]
    public string TenantScope { get; set; } = "0";
}

// 任务执行日志（纯日志表），对应表 mon_job_log
[SugarTable("mon_job_log")]
public class JobLog
{
    [SugarColumn(ColumnName = "job_log_id", IsPrimaryKey = true, IsIdentity = true)]
    public int JobLogId { get; set; }

    [SugarColumn(ColumnName = "job_name")]
    public string JobName { get; set; } = "";

    [SugarColumn(ColumnName = "job_group")]
    public string JobGroup { get; set; } = "";

    [SugarColumn(ColumnName = "invoke_target")]
    public string InvokeTarget { get; set; } = "";

    [SugarColumn(ColumnName = "job_message", IsNullable = true)]
    public string? JobMessage { get; set; }

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";

    [SugarColumn(ColumnName = "exception_info", ColumnDataType = "varchar(2000)")]
    public string ExceptionInfo { get; set; } = "";

    [SugarColumn(ColumnName = "create_time")]
    public DateTime CreateTime { get; set; }
}
