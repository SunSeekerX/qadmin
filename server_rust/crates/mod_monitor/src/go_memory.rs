use axum::extract::State;
use axum::http::StatusCode;
use axum::response::{IntoResponse, Response};
use axum::{Extension, Json};
use fred::interfaces::PubsubInterface;
use fred::prelude::*;
use sea_orm::{ActiveModelTrait, ColumnTrait, EntityTrait, IntoActiveModel, QueryFilter, Set};
use serde::{Deserialize, Serialize};
use std::time::Duration;

use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult, IntoCacheError, IntoDatabaseError};
use qadmin_core::{redis_keys, response::ApiResponse, time_utils};
use qadmin_infra::app_state::AppState;
use qadmin_mod_system::entities::sys_config;

const CONFIG_KEY: &str = "monitor_go_memory_limit_mib";
const MAX_LIMIT_MIB: u64 = 8_589_934_591;
const RELEASE_LOCK: &str = "if redis.call('GET', KEYS[1]) == ARGV[1] then return redis.call('DEL', KEYS[1]) end return 0";

#[derive(Debug, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct GoMemoryConfig {
  pub limit_mib: u64,
}

fn validate_limit(limit: u64) -> AppResult<()> {
  if limit > MAX_LIMIT_MIB {
    return Err(AppError::Validation("Go 内存软上限超出可精确表达的整数 MiB 范围".into()));
  }
  Ok(())
}

pub async fn get_config(State(state): State<AppState>) -> AppResult<ApiResponse<GoMemoryConfig>> {
  let row = sys_config::Entity::find()
    .filter(sys_config::Column::ConfigKey.eq(CONFIG_KEY))
    .one(&state.db_admin).await.db_err()?;
  let limit_mib = match row {
    None => 0,
    Some(row) => {
      if row.config_value.is_empty() || !row.config_value.bytes().all(|value| value.is_ascii_digit()) {
        return Err(AppError::Validation("Go 内存软上限配置无效".into()));
      }
      row.config_value.parse::<u64>().map_err(|_| AppError::Validation("Go 内存软上限配置无效".into()))?
    }
  };
  validate_limit(limit_mib)?;
  Ok(ApiResponse::success(GoMemoryConfig { limit_mib }))
}

// Rust 仅维护共享配置并广播,由 Go 进程调用自身 runtime 应用软上限.
async fn persist(state: &AppState, user: &CurrentUser, config: &GoMemoryConfig) -> AppResult<()> {
  let operator: Option<String> = state.redis.get(redis_keys::admin_name(user.user_id)).await.cache_err()?;
  let operator = operator.unwrap_or_else(|| format!("user#{}", user.user_id));
  let row = sys_config::Entity::find()
    .filter(sys_config::Column::ConfigKey.eq(CONFIG_KEY))
    .one(&state.db_admin).await.db_err()?;
  let now = time_utils::now_utc();
  let previous = row.as_ref().map(|value| value.config_value.as_str()).unwrap_or("0").to_owned();
  let is_new = row.is_none();
  let mut model = match row {
    Some(row) => row.into_active_model(),
    None => sys_config::ActiveModel {
      config_key: Set(CONFIG_KEY.into()), config_name: Set("Go 内存软上限(MiB)".into()), config_type: Set("N".into()),
      create_time: Set(now), create_by: Set(Some(operator.clone())), remark: Set(Some(String::new())),
      ..Default::default()
    },
  };
  model.config_value = Set(config.limit_mib.to_string());
  model.update_time = Set(now);
  model.update_by = Set(Some(operator.clone()));
  if is_new { model.insert(&state.db_admin).await.db_err()?; }
  else { model.update(&state.db_admin).await.db_err()?; }
  tracing::info!(previous_mib = %previous, limit_mib = config.limit_mib, operator, "Go 内存配置已保存");
  let publish = async {
    let _: i64 = state.redis.del(redis_keys::sys_config(CONFIG_KEY)).await.cache_err()?;
    let _: i64 = state.redis.next().publish(redis_keys::GO_MEMORY_CONFIG_CHANNEL, r#"{"entity":"go_memory_config","action":"reload"}"#).await.cache_err()?;
    Ok::<(), AppError>(())
  }.await;
  if let Err(error) = publish {
    tracing::error!(%error, "Go 内存配置已保存,刷新通知失败");
    return Err(AppError::BadRequest("配置已保存,进程刷新通知失败,请查看实际生效值".into()));
  }
  Ok(())
}

pub async fn save_config(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(config): Json<GoMemoryConfig>,
) -> AppResult<Response> {
  validate_limit(config.limit_mib)?;
  let token = format!("{:032x}", rand::random::<u128>());
  let acquired: bool = state.redis.set(
    redis_keys::GO_MEMORY_CONFIG_LOCK, &token,
    Some(Expiration::PX(redis_keys::GO_MEMORY_CONFIG_LOCK_TTL_MS)), Some(SetOptions::NX), false,
  ).await.cache_err()?;
  if !acquired {
    return Ok((StatusCode::CONFLICT, Json(serde_json::json!({"code":409,"msg":"其他管理员正在保存,请稍后重试"}))).into_response());
  }
  // 配置操作限 5 秒,短于固定 30 秒租约;取消请求后锁也有界过期,不留下永久锁.
  let result = tokio::time::timeout(Duration::from_secs(5), persist(&state, &user, &config)).await;
  let released: Result<i64, _> = state.redis.eval(RELEASE_LOCK, &[redis_keys::GO_MEMORY_CONFIG_LOCK], &[token.as_str()]).await;
  if let Err(error) = released { tracing::error!(%error, "Go 内存配置锁释放失败"); }
  result.map_err(|_| AppError::ServiceUnavailable("保存超时,配置可能已保存,请重新读取核对".into()))??;
  Ok(ApiResponse::success(config).into_response())
}
