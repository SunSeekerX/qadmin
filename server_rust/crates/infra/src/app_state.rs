use std::sync::Arc;

use fred::clients::Pool as RedisPool;
use sea_orm::DatabaseConnection;

use qadmin_core::config::AppConfig;

#[derive(Clone, Debug)]
pub struct EffectivePoolSizes {
  pub default: u32,
  pub admin: u32,
  pub client: u32,
  pub cron: u32,
}

#[derive(Clone)]
pub struct AppState {
  pub db: DatabaseConnection,        // default 池（通用热路径）
  pub db_admin: DatabaseConnection,  // admin CRUD
  pub db_client: DatabaseConnection, // user API
  pub db_cron: DatabaseConnection,   // cron jobs
  pub redis: RedisPool,
  pub config: Arc<AppConfig>,
  pub effective_pool_sizes: EffectivePoolSizes,
}
