namespace QAdmin.Middleware;

// 标记型特性：仅承载元数据，行为在全局过滤器里读取（避免每个特性单独注入 DI）。

public enum Logical { Or, And }

// 需要权限：[RequiresPermissions("system:user:query")] 或多权限 + 逻辑
// 可标注在方法（单端点）或控制器（整个控制器默认权限，方法级可覆盖，靠过滤器 LastOrDefault）
[AttributeUsage(AttributeTargets.Method | AttributeTargets.Class)]
public sealed class RequiresPermissionsAttribute : Attribute
{
    public string[] Perms { get; }
    public Logical Logical { get; }

    public RequiresPermissionsAttribute(params string[] perms)
    {
        Perms = perms;
        Logical = Logical.Or;
    }

    public RequiresPermissionsAttribute(Logical logical, params string[] perms)
    {
        Perms = perms;
        Logical = logical;
    }
}

// 数据权限：声明 SQL 中部门/用户表别名，过滤器据角色 dataScope 生成 WHERE 片段注入 HttpContext.Items["dataScope"]
[AttributeUsage(AttributeTargets.Method)]
public sealed class DataScopeAttribute : Attribute
{
    public string DeptAlias { get; }
    public string UserAlias { get; }

    public DataScopeAttribute(string deptAlias = "dept", string userAlias = "user")
    {
        DeptAlias = deptAlias;
        UserAlias = userAlias;
    }
}

// 操作日志：标题 + 业务类型（BusinessType 常量）
[AttributeUsage(AttributeTargets.Method)]
public sealed class LogAttribute : Attribute
{
    public string Title { get; }
    public string BusinessType { get; }
    public bool SaveRequest { get; set; } = true;
    public bool SaveResponse { get; set; } = true;

    public LogAttribute(string title, string businessType)
    {
        Title = title;
        BusinessType = businessType;
    }
}

// 防重复提交：interval 秒内同一 用户+方法+路径+参数 拒绝
[AttributeUsage(AttributeTargets.Method)]
public sealed class RepeatSubmitAttribute : Attribute
{
    public int Interval { get; }
    public RepeatSubmitAttribute(int interval = 5) => Interval = interval;
}
