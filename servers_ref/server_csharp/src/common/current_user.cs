using Microsoft.AspNetCore.Http;

namespace QAdmin.Common;

// 当前登录用户上下文：JWT 中间件解析后写入 HttpContext.Items，controller/service 读取。
public static class CurrentUser
{
    public const string KeyUserId = "userId";
    public const string KeyUserName = "userName";
    public const string KeyNickName = "nickName";
    public const string KeyDeptId = "deptId";
    public const string KeyDeptName = "deptName";
    public const string KeyTenantId = "tenantId";
    public const string KeyToken = "token";

    public static long UserId(this HttpContext ctx) =>
        ctx.Items.TryGetValue(KeyUserId, out var v) && v != null ? Convert.ToInt64(v) : 0;

    public static string UserName(this HttpContext ctx) =>
        ctx.Items.TryGetValue(KeyUserName, out var v) ? v as string ?? "" : "";

    public static string NickName(this HttpContext ctx) =>
        ctx.Items.TryGetValue(KeyNickName, out var v) ? v as string ?? "" : "";

    public static string? DeptId(this HttpContext ctx) =>
        ctx.Items.TryGetValue(KeyDeptId, out var v) ? v as string : null;

    public static string DeptName(this HttpContext ctx) =>
        ctx.Items.TryGetValue(KeyDeptName, out var v) ? v as string ?? "" : "";

    public static int TenantId(this HttpContext ctx) =>
        ctx.Items.TryGetValue(KeyTenantId, out var v) && v != null ? Convert.ToInt32(v) : 0;

    public static string Token(this HttpContext ctx) =>
        ctx.Items.TryGetValue(KeyToken, out var v) ? v as string ?? "" : "";
}
