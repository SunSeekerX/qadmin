use serde::Deserialize;

#[derive(Debug, Clone, Deserialize)]
pub struct AppConfig {
  pub app: ServerConfig,
  pub db: DbConfig,
  pub redis: RedisConfig,
  pub jwt: JwtConfig,
  // [人工决策-2026-06-20 17:26:57] 引入 ClickHouse（仅分析用，弱依赖），推翻 CLAUDE.md「本项目无 ClickHouse」
  pub clickhouse: Option<ClickHouseConfig>,
}

#[derive(Debug, Clone, Deserialize)]
pub struct ServerConfig {
  pub env: String,
  pub port: u16,
  pub api_prefix: String,
  pub is_demo_env: bool,
  pub is_open_doc: bool,
  pub mon_diag_public_enabled: bool,
  pub log_level: String,
  pub disable_cron: bool,
  pub request_trace: bool,
  pub http_log_style: String,
  pub stream_drain_timeout: u64,
  pub public_domain: String,
  pub public_domain_acc: String,
  pub worker_count: u32,
  // [人工决策-2026-06-14 02:33:09] 归档项目 server_rust 破例对齐三套后端共用数据(上传目录)，用户确认
  pub upload_path: String,
  // 业务时区：日志时间戳显示、前端时间字符串 ↔ UTC 转换均使用此值，DB 始终存 UTC
  pub biz_timezone: String,
}

#[derive(Debug, Clone, Deserialize)]
pub struct DbConfig {
  pub host: String,
  pub port: u16,
  pub user: String,
  pub password: String,
  pub database: String,
  pub pool_default: u32, // 默认连接池
  pub pool_admin: u32,   // 管理后台 CRUD
  pub pool_client: u32,  // 用户 API
  pub pool_cron: u32,    // 定时任务
  pub pool_peer_reserved: u32, // 其它后端预留连接数，用于跨后端预算自检
}

impl DbConfig {
  pub fn effective_pool(&self, raw: u32, worker_count: u32) -> u32 {
    (raw / worker_count.max(1)).max(1)
  }
}

#[derive(Debug, Clone, Deserialize)]
pub struct RedisConfig {
  pub host: String,
  pub port: u16,
  pub password: String,
  pub db: u8,
}

#[derive(Debug, Clone, Deserialize)]
pub struct ClickHouseConfig {
  pub url: String,
  pub user: String,
  pub password: String,
  pub database: String,
}

#[derive(Debug, Clone, Deserialize)]
pub struct JwtConfig {
  pub secret: String,
  pub token_period: u64,
  pub idle_period: u64,
}

impl AppConfig {
  pub fn from_env() -> Self {
    let env_val = |key: &str| -> String {
      std::env::var(key).unwrap_or_else(|_| panic!("环境变量 {} 未设置", key))
    };
    let env_val_or = |key: &str, default: &str| -> String {
      std::env::var(key).unwrap_or_else(|_| default.to_string())
    };
    let env_bool = |key: &str| -> bool { std::env::var(key).map(|v| v == "true").unwrap_or(false) };
    let env_u16 = |key: &str| -> u16 {
      env_val(key)
        .parse()
        .unwrap_or_else(|_| panic!("{} 不是有效的 u16", key))
    };

    let session_period = |key: &str| {
      std::env::var(key).ok().and_then(|v| v.parse::<u64>().ok()).filter(|v| *v > 0)
    };
    let token_period = session_period("ADMIN_SESSION_MAX_PERIOD")
      .unwrap_or_else(|| env_val_or("TOKEN_PERIOD", "2592000").parse().expect("TOKEN_PERIOD 不是有效数字"))
      .max(60);
    let cfg = Self {
      app: ServerConfig {
        env: env_val("APP_ENV"),
        port: std::env::var("SERVER_PORT")
          .unwrap_or_else(|_| "9811".to_string())
          .parse()
          .expect("SERVER_PORT 不是有效端口"),
        api_prefix: env_val_or("API_GLOBAL_PREFIX", "/api"),
        is_demo_env: env_bool("IS_DEMO_ENV"),
        is_open_doc: env_bool("IS_OPEN_DOC"),
        mon_diag_public_enabled: env_bool("MON_DIAG_PUBLIC_ENABLED"),
        log_level: env_val_or("LOG_LEVEL", "debug"),
        disable_cron: env_bool("DISABLE_CRON"),
        request_trace: env_bool("REQUEST_TRACE"),
        http_log_style: env_val_or("HTTP_LOG_STYLE", ""),
        stream_drain_timeout: std::env::var("STREAM_DRAIN_TIMEOUT")
          .unwrap_or_else(|_| "20000".to_string())
          .parse()
          .expect("STREAM_DRAIN_TIMEOUT 不是有效数字"),
        public_domain: env_val_or("PUBLIC_DOMAIN", "http://localhost:9811"),
        public_domain_acc: env_val_or("PUBLIC_DOMAIN_ACC", ""),
        worker_count: env_val_or("WORKER_COUNT", "1")
          .parse()
          .expect("WORKER_COUNT 不是有效的 u32"),
        // 三套后端共用 server_data/shared/uploads；未设时回退 public/upload(对齐原硬编码)
        upload_path: env_val_or("UPLOAD_PATH", "public/upload"),
        biz_timezone: env_val_or("BIZ_TIMEZONE", "Asia/Shanghai"),
      },
      db: DbConfig {
        host: env_val("DB_HOST"),
        port: env_u16("DB_PORT"),
        user: env_val("DB_USER"),
        password: env_val("DB_PASSWORD"),
        database: env_val("DB_DATABASE"),
        pool_default: std::env::var("DB_POOL_DEFAULT")
          .unwrap_or_else(|_| "80".to_string())
          .parse()
          .expect("DB_POOL_DEFAULT 不是有效数字"),
        pool_admin: std::env::var("DB_POOL_ADMIN")
          .unwrap_or_else(|_| "30".to_string())
          .parse()
          .expect("DB_POOL_ADMIN 不是有效数字"),
        pool_client: std::env::var("DB_POOL_CLIENT")
          .unwrap_or_else(|_| "60".to_string())
          .parse()
          .expect("DB_POOL_CLIENT 不是有效数字"),
        pool_cron: std::env::var("DB_POOL_CRON")
          .unwrap_or_else(|_| "30".to_string())
          .parse()
          .expect("DB_POOL_CRON 不是有效数字"),
        // 允许为 0：单独部署 Rust 或临时停掉 NestJS/Go 时设 DB_POOL_PEER_RESERVED=0
        pool_peer_reserved: std::env::var("DB_POOL_PEER_RESERVED")
          .unwrap_or_else(|_| "300".to_string())
          .parse()
          .expect("DB_POOL_PEER_RESERVED 不是有效数字"),
      },
      redis: RedisConfig {
        host: env_val("REDIS_HOST"),
        port: env_u16("REDIS_PORT"),
        password: std::env::var("REDIS_PASSWORD").unwrap_or_default(),
        db: std::env::var("REDIS_DB")
          .unwrap_or_else(|_| "0".to_string())
          .parse()
          .expect("REDIS_DB 不是有效数字"),
      },
      jwt: JwtConfig {
        secret: env_val("JWT_SECRET"),
        token_period,
        idle_period: session_period("ADMIN_SESSION_IDLE_PERIOD").unwrap_or(604800).min(token_period),
      },
      // CLICKHOUSE_URL 未设时为 None，代理池 CH flush/查询静默跳过（弱依赖）
      clickhouse: std::env::var("CLICKHOUSE_URL")
        .ok()
        .map(|url| ClickHouseConfig {
          url,
          user: env_val_or("CLICKHOUSE_USER", "default"),
          password: std::env::var("CLICKHOUSE_PASSWORD").unwrap_or_default(),
          database: env_val_or("CLICKHOUSE_DATABASE", "qadmin"),
        }),
    };
    // 非 dev 必须显式设置真实 JWT_SECRET，禁止用提交在仓库里的占位值（对齐 NestJS env.ts:61 的 fail-fast 意图）
    if !cfg.is_dev() {
      let placeholders = ["change-me-in-production", "CHANGE_ME"];
      if cfg.jwt.secret.is_empty() || placeholders.contains(&cfg.jwt.secret.as_str()) {
        panic!("生产环境必须设置真实的 JWT_SECRET，禁止使用占位值");
      }
    }
    cfg
  }

  pub fn is_dev(&self) -> bool {
    self.app.env == "development"
  }
}
