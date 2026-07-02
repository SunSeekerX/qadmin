use sea_orm::{ConnectOptions, Database, DatabaseConnection, DbErr};
use tracing::info;

use qadmin_core::config::DbConfig;

pub async fn init_db(config: &DbConfig, pool_size: u32) -> Result<DatabaseConnection, DbErr> {
  let url = format!(
    "mysql://{}:{}@{}:{}/{}",
    config.user, config.password, config.host, config.port, config.database
  );

  let mut opt = ConnectOptions::new(&url);
  opt.max_connections(pool_size)
    .sqlx_logging(true)
    .sqlx_logging_level(tracing::log::LevelFilter::Info)
    .sqlx_slow_statements_logging_settings(tracing::log::LevelFilter::Warn, std::time::Duration::from_secs(5));

  info!(
    "连接数据库 {}:{}/{} (pool={})",
    config.host, config.port, config.database, pool_size
  );

  Database::connect(opt).await
}
