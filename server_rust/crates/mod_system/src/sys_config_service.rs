use fred::interfaces::PubsubInterface;
use fred::prelude::*;
use sea_orm::*;

use crate::entities::sys_config;
use qadmin_core::error::{AppError, AppResult, IntoCacheError, IntoDatabaseError};
use qadmin_core::redis_keys;
use qadmin_core::response::PageData;
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

use crate::system_dto::{ConfigListQuery, CreateConfigBody, UpdateConfigBody};

pub struct ConfigService;

impl ConfigService {
  fn apply_filters(
    mut select: Select<sys_config::Entity>,
    query: &ConfigListQuery,
  ) -> Select<sys_config::Entity> {
    if let Some(ref name) = query.config_name {
      select = select.filter(sys_config::Column::ConfigName.contains(name));
    }
    if let Some(ref key) = query.config_key {
      select = select.filter(sys_config::Column::ConfigKey.contains(key));
    }
    if let Some(ref ct) = query.config_type {
      select = select.filter(sys_config::Column::ConfigType.eq(ct));
    }
    if let Some(ref params) = query.params {
      if let Some(begin) = &params.begin_time {
        if let Some(b) = qadmin_core::time_utils::biz_begin_to_utc(begin) {
          select = select.filter(sys_config::Column::CreateTime.gte(b));
        }
      }
      if let Some(end) = &params.end_time {
        if let Some(e) = qadmin_core::time_utils::biz_end_exclusive_to_utc(end) {
          select = select.filter(sys_config::Column::CreateTime.lt(e));
        }
      }
    }
    select
  }

  pub async fn list(
    state: &AppState,
    query: &ConfigListQuery,
  ) -> AppResult<PageData<sys_config::Model>> {
    let select = Self::apply_filters(sys_config::Entity::find(), query);

    let total = select.clone().count(&state.db_admin).await.db_err()?;
    let rows = select
      .order_by_desc(sys_config::Column::ConfigId)
      .offset(Some(query.pagination.offset()))
      .limit(Some(query.pagination.limit()))
      .all(&state.db_admin)
      .await
      .db_err()?;

    Ok(PageData::new(rows, total))
  }

  pub async fn list_all(
    state: &AppState,
    query: &ConfigListQuery,
  ) -> AppResult<Vec<sys_config::Model>> {
    let select = Self::apply_filters(sys_config::Entity::find(), query);
    select
      .order_by_desc(sys_config::Column::ConfigId)
      .all(&state.db_admin)
      .await
      .db_err()
  }

  pub async fn detail(state: &AppState, config_id: i64) -> AppResult<sys_config::Model> {
    sys_config::Entity::find_by_id(config_id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("配置不存在".into()))
  }

  pub async fn by_key(state: &AppState, config_key: &str) -> AppResult<String> {
    // 先查 Redis 缓存
    let cache_key = redis_keys::sys_config(config_key);
    let cached: Option<String> = state.redis.get(&cache_key).await.cache_err()?;
    if let Some(v) = cached {
      return Ok(v);
    }

    // 查数据库
    let config = sys_config::Entity::find()
      .filter(sys_config::Column::ConfigKey.eq(config_key))
      .one(&state.db_admin)
      .await
      .db_err()?;

    match config {
      Some(config) => {
        // 写入缓存
        state
          .redis
          .set::<(), _, _>(&cache_key, &config.config_value, None, None, false)
          .await
          .cache_err()?;
        Ok(config.config_value)
      }
      None => Ok(String::new()),
    }
  }

  pub async fn add(state: &AppState, body: CreateConfigBody, create_by: &str) -> AppResult<()> {
    let exists = sys_config::Entity::find()
      .filter(sys_config::Column::ConfigKey.eq(&body.config_key))
      .one(&state.db_admin)
      .await
      .db_err()?;
    if exists.is_some() {
      return Err(AppError::BadRequest(format!(
        "配置键名 {} 已存在",
        body.config_key
      )));
    }

    let now = time_utils::now_utc();
    let model = sys_config::ActiveModel {
      config_name: Set(body.config_name),
      config_key: Set(body.config_key.clone()),
      config_value: Set(body.config_value.clone()),
      config_type: Set(body.config_type.unwrap_or_else(|| "N".to_string())),
      create_by: Set(Some(create_by.to_string())),
      update_by: Set(Some(create_by.to_string())),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(body.remark.or(Some(String::new()))),
      ..Default::default()
    };

    sys_config::Entity::insert(model)
      .exec(&state.db_admin)
      .await
      .db_err()?;

    // 更新缓存
    let cache_key = redis_keys::sys_config(&body.config_key);
    state
      .redis
      .set::<(), _, _>(&cache_key, &body.config_value, None, None, false)
      .await
      .cache_err()?;

    // 通知所有进程刷新配置（非热路径，错误必须向上传播）
    let version: u64 = state.redis.incr(redis_keys::config_version()).await.cache_err()?;
    let _: i64 = state.redis.next().publish(redis_keys::config_refresh_channel(), version).await.cache_err()?;

    Ok(())
  }

  pub async fn update(state: &AppState, body: UpdateConfigBody, update_by: &str) -> AppResult<()> {
    let item = sys_config::Entity::find_by_id(body.config_id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("配置不存在".into()))?;

    // configKey 唯一性校验（排除自身），对齐 NestJS addOrUpdate
    if let Some(ref key) = body.config_key {
      let dup = sys_config::Entity::find()
        .filter(sys_config::Column::ConfigKey.eq(key))
        .filter(sys_config::Column::ConfigId.ne(body.config_id))
        .count(&state.db_admin)
        .await
        .db_err()?;
      if dup > 0 {
        return Err(AppError::BadRequest(format!("参数键名 {key} 已存在")));
      }
    }

    let old_key = item.config_key.clone();
    let now = time_utils::now_utc();
    let mut active: sys_config::ActiveModel = item.into();
    if let Some(name) = body.config_name {
      active.config_name = Set(name);
    }
    if let Some(ref key) = body.config_key {
      active.config_key = Set(key.clone());
    }
    if let Some(ref value) = body.config_value {
      active.config_value = Set(value.clone());
    }
    if let Some(ct) = body.config_type {
      active.config_type = Set(ct);
    }
    if body.remark.is_some() {
      active.remark = Set(body.remark);
    }
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);

    active.update(&state.db_admin).await.db_err()?;

    // 清除旧缓存
    let old_cache_key = redis_keys::sys_config(&old_key);
    let _: () = state.redis.del(&old_cache_key).await.cache_err()?;

    // 如果 key 或 value 更新了，写入新缓存
    if let (Some(new_key), Some(new_value)) = (&body.config_key, &body.config_value) {
      let new_cache_key = redis_keys::sys_config(new_key);
      state
        .redis
        .set::<(), _, _>(&new_cache_key, new_value, None, None, false)
        .await
        .cache_err()?;
    }

    // 通知所有进程刷新配置（非热路径，错误必须向上传播）
    let version: u64 = state.redis.incr(redis_keys::config_version()).await.cache_err()?;
    let _: i64 = state.redis.next().publish(redis_keys::config_refresh_channel(), version).await.cache_err()?;

    Ok(())
  }

  pub async fn remove(state: &AppState, config_ids: Vec<i64>) -> AppResult<()> {
    // 先查出 key，用于清缓存
    let configs = sys_config::Entity::find()
      .filter(sys_config::Column::ConfigId.is_in(config_ids.clone()))
      .all(&state.db_admin)
      .await
      .db_err()?;

    sys_config::Entity::delete_many()
      .filter(sys_config::Column::ConfigId.is_in(config_ids))
      .exec(&state.db_admin)
      .await
      .db_err()?;

    // 清缓存
    for config in configs {
      let cache_key = redis_keys::sys_config(&config.config_key);
      let _: () = state.redis.del(&cache_key).await.cache_err()?;
    }

    // 通知所有进程刷新配置（非热路径，错误必须向上传播）
    let version: u64 = state.redis.incr(redis_keys::config_version()).await.cache_err()?;
    let _: i64 = state.redis.next().publish(redis_keys::config_refresh_channel(), version).await.cache_err()?;

    Ok(())
  }

  // 清除所有配置缓存（SCAN + DEL，不用 KEYS 命令）
  pub async fn refresh_cache(state: &AppState) -> AppResult<()> {
    use tokio_stream::StreamExt;
    let pattern = redis_keys::sys_config("*");
    let mut keys: Vec<String> = Vec::new();
    let mut stream = state.redis.next().scan_buffered(&pattern, Some(200), None);
    while let Some(result) = stream.next().await {
      let key: fred::types::Key = result.cache_err()?;
      keys.push(key.as_str_lossy().to_string());
    }
    if !keys.is_empty() {
      state.redis.del::<(), _>(keys).await.cache_err()?;
    }

    // 通知所有进程刷新配置（非热路径，错误必须向上传播）
    let version: u64 = state.redis.incr(redis_keys::config_version()).await.cache_err()?;
    let _: i64 = state.redis.next().publish(redis_keys::config_refresh_channel(), version).await.cache_err()?;

    Ok(())
  }
}
