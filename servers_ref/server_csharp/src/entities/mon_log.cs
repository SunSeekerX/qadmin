using SqlSugar;

namespace QAdmin.Entities;

// 操作日志（纯日志表，无 BaseEntity），对应表 mon_oper_log
[SugarTable("mon_oper_log")]
public class OperLog
{
    [SugarColumn(ColumnName = "oper_id", IsPrimaryKey = true, IsIdentity = true)]
    public int OperId { get; set; }

    [SugarColumn(ColumnName = "title")]
    public string Title { get; set; } = "";

    [SugarColumn(ColumnName = "business_type")]
    public string BusinessType { get; set; } = "0";

    [SugarColumn(ColumnName = "method")]
    public string Method { get; set; } = "";

    [SugarColumn(ColumnName = "request_method")]
    public string RequestMethod { get; set; } = "";

    [SugarColumn(ColumnName = "operator_type")]
    public string OperatorType { get; set; } = "0";

    [SugarColumn(ColumnName = "oper_name")]
    public string OperName { get; set; } = "";

    [SugarColumn(ColumnName = "dept_name")]
    public string DeptName { get; set; } = "";

    [SugarColumn(ColumnName = "oper_url")]
    public string OperUrl { get; set; } = "";

    [SugarColumn(ColumnName = "oper_ip")]
    public string OperIp { get; set; } = "";

    [SugarColumn(ColumnName = "oper_location")]
    public string OperLocation { get; set; } = "";

    [SugarColumn(ColumnName = "oper_param", ColumnDataType = "varchar(2000)")]
    public string OperParam { get; set; } = "";

    [SugarColumn(ColumnName = "json_result", ColumnDataType = "varchar(2000)")]
    public string JsonResult { get; set; } = "";

    [SugarColumn(ColumnName = "status")]
    public int Status { get; set; }

    // 列名就叫 errorMsg（camelCase，NestJS @Column name:'errorMsg'）
    [SugarColumn(ColumnName = "errorMsg", ColumnDataType = "varchar(2000)")]
    public string ErrorMsg { get; set; } = "";

    [SugarColumn(ColumnName = "oper_time")]
    public DateTime OperTime { get; set; }
}

// 登录日志（纯日志表），对应表 mon_logininfor
[SugarTable("mon_logininfor")]
public class Logininfor
{
    [SugarColumn(ColumnName = "info_id", IsPrimaryKey = true, IsIdentity = true)]
    public int InfoId { get; set; }

    [SugarColumn(ColumnName = "user_name")]
    public string UserName { get; set; } = "";

    [SugarColumn(ColumnName = "ipaddr")]
    public string Ipaddr { get; set; } = "";

    [SugarColumn(ColumnName = "login_location")]
    public string LoginLocation { get; set; } = "";

    [SugarColumn(ColumnName = "browser")]
    public string Browser { get; set; } = "";

    [SugarColumn(ColumnName = "os")]
    public string Os { get; set; } = "";

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";

    [SugarColumn(ColumnName = "msg")]
    public string Msg { get; set; } = "";

    [SugarColumn(ColumnName = "login_time")]
    public DateTime LoginTime { get; set; }
}
