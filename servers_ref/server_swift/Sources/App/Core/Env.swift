import Vapor

// 环境变量单一入口（对齐 NestJS server/src/common/env.ts、C# AppConfig）。
// 业务代码一律从 Env.shared 取值，禁止散落读 Environment.get。
// 关键项缺失 fail-fast（构造时 fatalError），不做兜底回退。
struct Env {
    // App
    let appEnv: String
    let isDev: Bool
    let serverPort: Int
    let apiGlobalPrefix: String
    let tokenPeriod: Int
    let adminSessionIdlePeriod: Int
    let bizTimezone: String
    let tenantEnable: Bool
    let isDemoEnv: Bool
    let frontendMaintenanceDisabled: Bool
    let frontendFixtureEnabled: Bool
    let frontendFixtureContainer: Bool
    let frontendFixtureBackground: Bool

    // i18n
    let i18nEnabled: Bool
    let i18nDefaultLang: String
    let i18nForceLang: String?

    // CORS
    let corsOrigins: [String]

    // JWT
    let jwtSecret: String

    // 字段级加密（AES-256-GCM），dev 默认与各后端一致
    let fieldEncryptKey: String

    // 用户态上传根目录（common/upload + 头像，落盘后经 /upload 前缀静态托管）。各后端共用 server_data/shared/uploads
    let uploadPath: String

    // Database
    let dbHost: String
    let dbPort: Int
    let dbUser: String
    let dbPassword: String
    let dbDatabase: String

    // Redis
    let redisHost: String
    let redisPort: Int
    let redisDb: Int
    let redisPassword: String

    // ClickHouse（弱依赖，仅分析/监控；缺失则 CH 监控降级 connected:false）
    let clickhouseUrl: String?
    let clickhouseUser: String
    let clickhousePassword: String
    let clickhouseDatabase: String
    let clickhouseDdlDir: String?

    // 诊断公开通道开关（/monitor/diag/* 持 diag key 免登录访问；默认关闭）
    let monDiagPublicEnabled: Bool

    // API 访问日志（infra/api_log）：开关默认开启；清理保留天数 0=关闭清理
    let apiAccessLogEnable: Bool
    let apiAccessLogRetentionDays: Int
    let apiErrorLogRetentionDays: Int

    static let shared = Env()

    private init() {
        let appEnv = Environment.get("APP_ENV") ?? "development"
        self.appEnv = appEnv
        self.isDev = appEnv == "development"
        self.frontendMaintenanceDisabled = Environment.get("DISABLE_CRON") == "true"
        self.frontendFixtureEnabled = Environment.get("FRONTEND_FIXTURE_PORT") != nil
        self.frontendFixtureContainer = Environment.get("FRONTEND_FIXTURE_CONTAINER") == "true"
        self.frontendFixtureBackground = Environment.get("FRONTEND_FIXTURE_BACKGROUND") == "true"
        self.serverPort = self.frontendFixtureEnabled ? Env.int("FRONTEND_FIXTURE_PORT",10111) : Env.int("SERVER_PORT", 10111)
        self.apiGlobalPrefix = Environment.get("API_GLOBAL_PREFIX") ?? ""
        let maximum = Env.int("ADMIN_SESSION_MAX_PERIOD", 0)
        let idle = Env.int("ADMIN_SESSION_IDLE_PERIOD", 0)
        self.tokenPeriod = max(60, maximum > 0 ? maximum : Env.int("TOKEN_PERIOD", 2_592_000))
        self.adminSessionIdlePeriod = min(self.tokenPeriod, idle > 0 ? idle : 604_800)
        self.bizTimezone = Environment.get("BIZ_TIMEZONE") ?? "Asia/Shanghai"
        self.tenantEnable = Environment.get("TENANT_ENABLE") != "false"
        self.isDemoEnv = Environment.get("IS_DEMO_ENV") == "true"

        self.i18nEnabled = Environment.get("I18N_ENABLED") != "false"
        self.i18nDefaultLang = Environment.get("I18N_DEFAULT_LANG") ?? "zh-CN"
        self.i18nForceLang = Environment.get("I18N_FORCE_LANG")

        self.corsOrigins = (Environment.get("CORS_ORIGINS") ?? "")
            .split(separator: ",").map { $0.trimmingCharacters(in: .whitespaces) }.filter { !$0.isEmpty }

        // dev 共享密钥与各后端一致；非 dev 必须显式配置非空
        let secret = Environment.get("JWT_SECRET") ?? (appEnv == "development" ? "qadmin-dev-shared-jwt-secret" : "")
        self.jwtSecret = secret

        // 字段加密密钥：dev 默认与各后端一致（对齐 NestJS FIELD_ENCRYPT_KEY 默认值）
        self.fieldEncryptKey = Environment.get("FIELD_ENCRYPT_KEY") ?? (appEnv == "development" ? "qadmin-dev-field-key" : "")

        // 用户态上传根目录（servers_ref 比根级后端多一层，默认 ../../server_data/shared/uploads，对齐 php/csharp）
        self.uploadPath = Environment.get("UPLOAD_PATH") ?? "../../server_data/shared/uploads"

        self.dbHost = Environment.get("DB_HOST") ?? ""
        self.dbPort = Env.int("DB_PORT", 3306)
        self.dbUser = Environment.get("DB_USER") ?? ""
        self.dbPassword = Environment.get("DB_PASSWORD") ?? ""
        self.dbDatabase = Environment.get("DB_DATABASE") ?? ""

        self.redisHost = Environment.get("REDIS_HOST") ?? ""
        self.redisPort = Env.int("REDIS_PORT", 6379)
        self.redisDb = Env.int("REDIS_DB", 0)
        self.redisPassword = Environment.get("REDIS_PASSWORD") ?? ""

        // ClickHouse 弱依赖：URL 缺失则 CH 监控降级，不 fail-fast
        let chUrl = Environment.get("CLICKHOUSE_URL")
        self.clickhouseUrl = (chUrl?.isEmpty == false) ? chUrl : nil
        self.clickhouseUser = Environment.get("CLICKHOUSE_USER") ?? "default"
        self.clickhousePassword = Environment.get("CLICKHOUSE_PASSWORD") ?? ""
        self.clickhouseDatabase = Environment.get("CLICKHOUSE_DATABASE") ?? ""
        self.clickhouseDdlDir = Environment.get("CLICKHOUSE_DDL_DIR")

        self.monDiagPublicEnabled = Environment.get("MON_DIAG_PUBLIC_ENABLED") == "true"

        // API 访问日志：默认开启，可 API_ACCESS_LOG_ENABLE=false 关闭；保留天数对齐 NestJS（访问 7 / 错误 30）
        self.apiAccessLogEnable = Environment.get("API_ACCESS_LOG_ENABLE") != "false"
        self.apiAccessLogRetentionDays = Env.int("API_ACCESS_LOG_RETENTION_DAYS", 7)
        self.apiErrorLogRetentionDays = Env.int("API_ERROR_LOG_RETENTION_DAYS", 30)

        // 关键配置 fail-fast（对齐 NestJS env.ts requiredNonEmpty）
        let required: [(String, String)] = [
            ("DB_HOST", dbHost), ("DB_USER", dbUser), ("DB_DATABASE", dbDatabase),
            ("REDIS_HOST", redisHost), ("JWT_SECRET", jwtSecret),
        ]
        for (name, value) in required where value.isEmpty {
            fatalError("[env] 缺少必需配置: \(name)")
        }
    }

    private static func int(_ key: String, _ fallback: Int) -> Int {
        guard let raw = Environment.get(key), let v = Int(raw) else { return fallback }
        return v
    }
}
