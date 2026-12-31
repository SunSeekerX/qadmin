namespace QAdmin.Config;

// 配置 POCO，绑定自 appsettings.<env>.json。
// 信任配置已正确填写，不做防御性默认（缺失即启动失败）。
public sealed class AppConfig
{
    public AppSection App { get; set; } = new();
    public DbSection Db { get; set; } = new();
    public RedisSection Redis { get; set; } = new();
    public ClickHouseSection ClickHouse { get; set; } = new();
}

public sealed class AppSection
{
    public string Env { get; set; } = "development";
    public int Port { get; set; }
    public string ApiPrefix { get; set; } = "/api-cs";
    public bool IsOpenDoc { get; set; }
    public bool IsDemoEnv { get; set; }
    public bool DisableCron { get; set; }
    public string UploadPath { get; set; } = "";
    public int TokenPeriod { get; set; } = 2592000;
    public int AdminSessionMaxPeriod { get; set; }
    public int AdminSessionIdlePeriod { get; set; }
    public int SessionMaxSeconds => Math.Max(60, AdminSessionMaxPeriod > 0 ? AdminSessionMaxPeriod : TokenPeriod);
    public int SessionIdleSeconds => Math.Min(SessionMaxSeconds, AdminSessionIdlePeriod > 0 ? AdminSessionIdlePeriod : 604800);
    public string JwtSecret { get; set; } = "";
    // 多租户开关：对齐 NestJS。基座默认 false（平台单租户 tenant_id=0）
    public bool TenantEnable { get; set; }
    public bool DevLog { get; set; }

    // i18n 错误码契约开关（对齐 NestJS env I18N_*）：
    // I18nEnabled=false → 不看请求头，固定用 I18nDefaultLang（只服务中国大陆时设 false 即全程中文）
    // I18nForceLang 非空 → 强制锁定该语言（优先级高于协商，即使 Enabled）
    public bool I18nEnabled { get; set; } = true;
    public string I18nDefaultLang { get; set; } = "zh-CN";
    public string? I18nForceLang { get; set; }

    // AI 诊断公开通道开关（对齐 NestJS env MON_DIAG_PUBLIC_ENABLED）：
    // 默认关闭 → /monitor/diag/* 端点对外不暴露存在（404）。开启后还需持正确 X-Diag-Key 才放行
    public bool MonDiagPublicEnabled { get; set; }

    public bool IsDev => Env == "development";
}

public sealed class DbSection
{
    public string Host { get; set; } = "";
    public int Port { get; set; }
    public string Database { get; set; } = "";
    public string User { get; set; } = "";
    public string Password { get; set; } = "";
    public int MaxPoolSize { get; set; } = 50;

    // 对齐 Go DSN：UTC 存储 + clientFoundRows（UPDATE 受影响行=匹配行，避免无变化更新误判 404）
    public string ConnectionString =>
        $"server={Host};port={Port};database={Database};user={User};password={Password};" +
        "charset=utf8mb4;SslMode=None;AllowPublicKeyRetrieval=true;UseAffectedRows=false;" +
        $"MaximumPoolSize={MaxPoolSize};ConnectionReset=false;";
}

public sealed class RedisSection
{
    public string Host { get; set; } = "";
    public int Port { get; set; }
    public string Password { get; set; } = "";
    public int Db { get; set; }

    public string ConnectionString
    {
        get
        {
            var auth = string.IsNullOrEmpty(Password) ? "" : $",password={Password}";
            return $"{Host}:{Port},defaultDatabase={Db},abortConnect=false{auth}";
        }
    }
}

// ClickHouse（仅分析用，弱依赖）：走 HTTP 接口(8123)，缺失/连不上不阻塞启动，业务不依赖其查询结果。
// 对齐 NestJS env CLICKHOUSE_URL/USER/PASSWORD/DATABASE（dev=qadmin_dev / prod=qadmin）。
// 环境变量覆盖：ClickHouse__Url / ClickHouse__User / ... （或 appsettings ClickHouse 段）。
public sealed class ClickHouseSection
{
    public string Url { get; set; } = "http://127.0.0.1:8123";
    public string User { get; set; } = "default";
    public string Password { get; set; } = "";
    public string Database { get; set; } = "";
    // DDL 文件目录（含 clickhouse_ddl.sql），缺省按 cwd 上溯到共享数据目录（对齐 NestJS CLICKHOUSE_DDL_DIR）
    public string? DdlDir { get; set; }
}
