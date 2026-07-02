namespace QAdmin.Modules.Login;

// 对齐 NestJS ReqLoginDto：uuid? / code? / username / password / tenantId?
public sealed class ReqLogin
{
    public string? Uuid { get; set; }
    public string? Code { get; set; }
    public string Username { get; set; } = "";
    public string Password { get; set; } = "";
    public int? TenantId { get; set; }
}
