use std::sync::Arc;

use tokio::net::TcpListener;
use tracing::{info, warn};

use qadmin_core::config::AppConfig;
use qadmin_infra::{app_state::{AppState, EffectivePoolSizes}, cache, db};

mod router;
mod route_registry;

// DEV_LOG=1 时按级别把日志落盘到三套后端共用的 server_data/shared/logs/rust/{debug,info,warn,error}.log
// [人工决策-2026-06-14 02:33:09] 归档项目 server_rust 破例对齐共用数据(日志)，用户确认；默认 dev 不落盘，DEV_LOG=1 才开，启动截断、无 ANSI
fn dev_log_file_layers<S>() -> Option<Vec<Box<dyn tracing_subscriber::Layer<S> + Send + Sync>>>
where
  S: tracing::Subscriber + for<'a> tracing_subscriber::registry::LookupSpan<'a>,
{
  use tracing::Level;
  use tracing_subscriber::filter::filter_fn;
  use tracing_subscriber::Layer;

  let on = matches!(std::env::var("DEV_LOG").ok().as_deref(), Some("1") | Some("true"));
  if !on {
    return None;
  }
  let dir = std::path::Path::new("../server_data/shared/logs/rust");
  if let Err(e) = std::fs::create_dir_all(dir) {
    eprintln!("[dev_log] mkdir {} 失败: {e}", dir.display());
    return None;
  }
  // (文件名, 该文件接收的级别判定)；error.log 收 ERROR，debug.log 兼收 TRACE，其余各自独占
  let specs: [(&str, fn(&Level) -> bool); 4] = [
    ("debug.log", |l| matches!(*l, Level::DEBUG | Level::TRACE)),
    ("info.log", |l| *l == Level::INFO),
    ("warn.log", |l| *l == Level::WARN),
    ("error.log", |l| *l == Level::ERROR),
  ];
  let mut layers: Vec<Box<dyn Layer<S> + Send + Sync>> = Vec::new();
  for (name, level_match) in specs {
    let file = match std::fs::OpenOptions::new()
      .create(true)
      .write(true)
      .truncate(true)
      .open(dir.join(name))
    {
      Ok(f) => f,
      Err(e) => {
        eprintln!("[dev_log] 打开 {name} 失败: {e}");
        continue;
      }
    };
    let layer = tracing_subscriber::fmt::layer()
      .with_ansi(false)
      .with_writer(move || file.try_clone().expect("clone dev log file"))
      .with_filter(filter_fn(move |meta| level_match(meta.level())));
    layers.push(layer.boxed());
  }
  Some(layers)
}

#[tokio::main]
async fn main() {
  // Windows 启用 ANSI 颜色支持
  #[cfg(windows)]
  { let _ = enable_ansi_support::enable_ansi_support(); }

  // 加载环境变量文件：APP_ENV=development → .env.development（默认 development）
  let app_env = std::env::var("APP_ENV").unwrap_or_else(|_| "development".to_string());
  let env_file = format!(".env.{app_env}");
  dotenvy::from_filename(&env_file)
    .unwrap_or_else(|e| panic!("加载环境变量文件 {} 失败: {}", env_file, e));

  // 初始化配置
  let config = AppConfig::from_env();

  // 初始化业务时区（日志时间戳与业务日期解析统一从 AppConfig 注入，需在 tracing 初始化前设置）
  qadmin_core::pretty_log::init_biz_timezone(&config.app.biz_timezone);
  qadmin_core::time_utils::init_biz_timezone(&config.app.biz_timezone);

  // 初始化日志
  let is_dev = config.is_dev();
  qadmin_core::colors::init(is_dev);
  qadmin_core::http_logger::init(is_dev, &config.app.http_log_style);

  let log_filter = format!(
    "qadmin_app={level},qadmin_middleware={level},qadmin_mod_system={level},qadmin_mod_monitor={level},qadmin_mod_biz_proxy_pool={level},tower_http=off,sea_orm={level},fred={level},sqlx::query=warn",
    level = config.app.log_level
  );
  let env_filter = tracing_subscriber::EnvFilter::try_from_default_env()
    .unwrap_or_else(|_| log_filter.into());

  {
    use tracing_subscriber::Layer;
    use tracing_subscriber::layer::SubscriberExt;
    use tracing_subscriber::util::SubscriberInitExt;

    // stdout: DEBUG/INFO/TRACE; stderr: WARN/ERROR
    fn is_warn_or_error(meta: &tracing::Metadata<'_>) -> bool {
      matches!(*meta.level(), tracing::Level::WARN | tracing::Level::ERROR)
    }

    if is_dev {
      let stdout_layer = tracing_subscriber::fmt::layer()
        .event_format(qadmin_core::pretty_log::NestFormatter::new())
        .with_writer(std::io::stdout)
        .with_filter(tracing_subscriber::filter::filter_fn(|meta| !is_warn_or_error(meta)));

      let stderr_layer = tracing_subscriber::fmt::layer()
        .event_format(qadmin_core::pretty_log::NestFormatter::new())
        .with_writer(std::io::stderr)
        .with_filter(tracing_subscriber::filter::filter_fn(is_warn_or_error));

      tracing_subscriber::registry()
        .with(env_filter)
        .with(stdout_layer)
        .with(stderr_layer)
        .with(dev_log_file_layers())
        .with(qadmin_infra::slow_query::SlowQueryLayer)
        .init();
    } else {
      // prod 同样用 NestFormatter（colors::init(false) 已关颜色，输出纯文本），格式对齐 llysc；落盘轮转由容器 entrypoint 负责
      let stdout_layer = tracing_subscriber::fmt::layer()
        .event_format(qadmin_core::pretty_log::NestFormatter::new())
        .with_writer(std::io::stdout)
        .with_filter(tracing_subscriber::filter::filter_fn(|meta| !is_warn_or_error(meta)));

      let stderr_layer = tracing_subscriber::fmt::layer()
        .event_format(qadmin_core::pretty_log::NestFormatter::new())
        .with_writer(std::io::stderr)
        .with_filter(tracing_subscriber::filter::filter_fn(is_warn_or_error));

      tracing_subscriber::registry()
        .with(env_filter)
        .with(stdout_layer)
        .with(stderr_layer)
        .with(dev_log_file_layers())
        .with(qadmin_infra::slow_query::SlowQueryLayer)
        .init();
    }
  }

  // 记录进程启动时间（用于 uptime 计算）
  qadmin_mod_monitor::mon_server_handler::init_process_start();

  info!("qadmin server_rust 启动中...");
  info!("环境: {}, 端口: {}", config.app.env, config.app.port);
  info!(
    "运行模型: 单进程 worker, workerId={}, WORKER_COUNT={} (仅连接池切分)",
    qadmin_core::worker::worker_id(),
    config.app.worker_count
  );

  // 初始化 4 个 MySQL 连接池（按 WORKER_COUNT 切分）
  let db_cfg = &config.db;
  let wc = config.app.worker_count;
  let eff = |raw: u32| db_cfg.effective_pool(raw, wc);
  let (db, db_admin, db_client, db_cron) = tokio::try_join!(
    db::init_db(db_cfg, eff(db_cfg.pool_default)),
    db::init_db(db_cfg, eff(db_cfg.pool_admin)),
    db::init_db(db_cfg, eff(db_cfg.pool_client)),
    db::init_db(db_cfg, eff(db_cfg.pool_cron)),
  )
  .expect("数据库连接失败");
  info!(
    "数据库连接完成 WORKER_COUNT={wc} (default={}, admin={}, client={}, cron={})",
    eff(db_cfg.pool_default), eff(db_cfg.pool_admin), eff(db_cfg.pool_client), eff(db_cfg.pool_cron)
  );

  // 启动自检：跨后端连接池预算 vs MySQL max_connections
  check_db_pool_budget(&db, db_cfg).await;

  // 初始化 Redis
  let redis_pool = cache::init_redis(&config.redis)
    .await
    .expect("Redis 连接失败");

  // 构建 AppState
  let effective_pool_sizes = EffectivePoolSizes {
    default: eff(db_cfg.pool_default),
    admin: eff(db_cfg.pool_admin),
    client: eff(db_cfg.pool_client),
    cron: eff(db_cfg.pool_cron),
  };
  let state = AppState {
    db,
    db_admin,
    db_client,
    db_cron,
    redis: redis_pool,
    config: Arc::new(config.clone()),
    effective_pool_sizes,
  };

  qadmin_mod_monitor::api_observability::initialize(state.clone()).await;
  qadmin_mod_monitor::frontend_observability::initialize(state.clone()).await;
  // 启动 Worker 注册 + 后台任务
  let trend_sampler = Arc::new(qadmin_mod_monitor::mon_worker_service::TrendSampler::new());
  qadmin_mod_monitor::mon_worker_service::WorkerRegistryService::register(&state.redis).await;
  qadmin_mod_monitor::mon_worker_service::start_worker_background_tasks(
    state.clone(),
    trend_sampler.clone(),
  );
  // 启动资源监控后台任务
  qadmin_mod_monitor::mon_resource_service::start_resource_background_tasks(state.clone());
  // 启动 sys_job 通用 cron 调度器（与 NestJS 同构，跨后端抢分布式锁恰好执行一次）
  if !state.config.app.disable_cron {
    qadmin_mod_monitor::mon_job_scheduler::start_job_scheduler(state.clone());
  } else {
    info!("DISABLE_CRON=true，跳过 sys_job 调度器");
  }
  // 启动 API 日志定时清理（每天 18:00 UTC，分布式锁跨后端只执行一次）
  if !state.config.app.disable_cron {
    qadmin_mod_base_api_log::cleanup::start_api_log_cleanup(state.clone());
  } else {
    info!("DISABLE_CRON=true，跳过 API 日志清理任务");
  }

  // 敏感词 L1 DFA 预热（从 DB 重建内存 trie，失败仅告警不阻塞启动）
  if let Err(e) = qadmin_mod_base_sensitive_word::SensitiveWordService::reload(&state).await {
    tracing::warn!("敏感词 DFA 预热失败: {e}");
  }

  // 初始化路由元数据注册表（必须在 build_router 前，middleware 运行时依赖它）
  route_registry::init();

  // 构建路由
  let (app, proxy_pool_state) = router::build_router(state.clone(), trend_sampler).await;

  // 启动
  let addr = format!("0.0.0.0:{}", config.app.port);
  let listener = TcpListener::bind(&addr).await.expect("端口绑定失败");

  // 启动 Banner
  let local_ip = get_local_ip();
  let pid = std::process::id();
  let prefix = &config.app.api_prefix;
  let now_utc = chrono::Utc::now();
  let biz_time = qadmin_core::time_utils::format_biz_time(&now_utc.naive_utc());
  println!(
    "\n     \x1b[36m[PID {pid}] App running at:\x1b[0m\
     \n     - APP_ENV:  \x1b[32m{env}\x1b[0m\
     \n     - Locale:   \x1b[32m{locale}\x1b[0m\
     \n     - 业务时区: \x1b[33m{biz_time}\x1b[0m\
     \n     - Local:    \x1b[32mhttp://localhost:{port}{prefix}/\x1b[0m\
     \n     - Network:  \x1b[32mhttp://{local_ip}:{port}{prefix}/\x1b[0m\n",
    env = config.app.env,
    locale = now_utc.to_rfc2822(),
    port = config.app.port,
  );

  // 优雅关闭
  axum::serve(
    listener,
    app.into_make_service_with_connect_info::<std::net::SocketAddr>(),
  )
  .with_graceful_shutdown(shutdown_signal())
  .await
  .expect("服务异常退出");

  // serve 返回后执行 shutdown cleanup
  shutdown_cleanup(&state, &proxy_pool_state).await;
}

async fn shutdown_signal() {
  let ctrl_c = tokio::signal::ctrl_c();
  #[cfg(unix)]
  {
    let mut sigterm =
      tokio::signal::unix::signal(tokio::signal::unix::SignalKind::terminate())
        .expect("SIGTERM handler 安装失败");
    tokio::select! {
      _ = ctrl_c => info!("收到 SIGINT，正在优雅退出..."),
      _ = sigterm.recv() => info!("收到 SIGTERM，正在优雅退出..."),
    }
  }
  #[cfg(not(unix))]
  {
    ctrl_c.await.expect("CTRL+C handler 安装失败");
    info!("收到关闭信号，正在优雅退出...");
  }
}

async fn shutdown_cleanup(
  state: &AppState,
  proxy_pool_state: &qadmin_mod_biz_proxy_pool::proxy_pool_sync::ProxyPoolState,
) {
  info!("执行 shutdown cleanup...");
  qadmin_mod_monitor::api_observability::shutdown().await;
  qadmin_mod_monitor::frontend_observability::shutdown().await;

  // Monitor worker 注销 (qadmin:workers hash + heartbeat + snapshots)
  qadmin_mod_monitor::mon_worker_service::WorkerRegistryService::deregister(&state.redis).await;

  // 代理池 flush：运行态统计回 Redis + per-context 快照落 MySQL
  proxy_pool_state.flush_stats_to_redis().await;
  proxy_pool_state.flush_snapshots_to_mysql().await;

  info!("Shutdown cleanup 完成");
}

fn get_local_ip() -> String {
  use std::net::UdpSocket;
  UdpSocket::bind("0.0.0.0:0")
    .and_then(|s| { s.connect("8.8.8.8:80")?; s.local_addr() })
    .map(|addr| addr.ip().to_string())
    .unwrap_or_else(|_| "127.0.0.1".to_string())
}

// 启动自检：本实例满载连接池(4 池基数之和) + 其它后端预留 vs MySQL max_connections
// 只告警不阻塞启动
async fn check_db_pool_budget(db: &sea_orm::DatabaseConnection, db_cfg: &qadmin_core::config::DbConfig) {
  use sea_orm::{ConnectionTrait, DbBackend, Statement};
  let row = match db
    .query_one_raw(Statement::from_string(
      DbBackend::MySql,
      "SHOW VARIABLES LIKE 'max_connections'".to_string(),
    ))
    .await
  {
    Ok(r) => r,
    Err(e) => {
      warn!("[DB连接池] 自检失败: {e}");
      return;
    }
  };
  let Some(max_connections) = row
    .and_then(|r| r.try_get::<String>("", "Value").ok())
    .and_then(|v| v.parse::<u32>().ok())
  else {
    return;
  };
  // 本实例满载物理连接 ≈ 4 池基数之和
  let instance_total =
    db_cfg.pool_default + db_cfg.pool_admin + db_cfg.pool_client + db_cfg.pool_cron;
  let cross_backend_total = instance_total + db_cfg.pool_peer_reserved;
  if cross_backend_total > max_connections {
    warn!(
      "[DB连接池] 本实例满载 {instance_total} + 其它后端预留 {} = {cross_backend_total} 超过 MySQL max_connections={max_connections}，请调高 max_connections 或下调 DB_POOL_*（含 DB_POOL_PEER_RESERVED）",
      db_cfg.pool_peer_reserved
    );
  } else {
    info!(
      "[DB连接池] 跨后端总预算 {cross_backend_total}(本实例 {instance_total} + 预留 {}) / max_connections={max_connections}",
      db_cfg.pool_peer_reserved
    );
  }
}
