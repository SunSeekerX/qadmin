use fred::prelude::*;
use tracing::info;

use qadmin_core::config::RedisConfig;

pub async fn init_redis(config: &RedisConfig) -> Result<Pool, fred::error::Error> {
  let url = if config.password.is_empty() {
    format!("redis://{}:{}/{}", config.host, config.port, config.db)
  } else {
    format!(
      "redis://:{}@{}:{}/{}",
      config.password, config.host, config.port, config.db
    )
  };

  let redis_config = fred::types::config::Config::from_url(&url)?;
  let pool = Pool::new(redis_config, None, None, None, 6)?;

  info!("连接 Redis {}:{}/{}", config.host, config.port, config.db);

  pool.init().await?;
  info!("Redis 连接池就绪（6 连接）");

  Ok(pool)
}
