// 缓存监控，对齐 NestJS mon_cache.service.ts
// 安全边界：cacheName 必须是白名单类别、cacheKey 必须落在白名单前缀下，
// 故意排除运行态协同 key（qadmin:workers / 分布式锁 / 防重），防经 UI 破坏多后端协同

use fred::prelude::*;
use fred::types::InfoKind;
use serde::Serialize;
use serde_json::{json, Map, Value};
use tokio_stream::StreamExt;

use qadmin_core::error::{AppError, AppResult, IntoCacheError};
use qadmin_core::redis_keys;
use qadmin_infra::app_state::AppState;

#[derive(Serialize, Clone, Copy)]
#[serde(rename_all = "camelCase")]
pub struct CacheCategory {
  pub cache_name: &'static str,
  pub remark: &'static str,
}

const fn cat(cache_name: &'static str, remark: &'static str) -> CacheCategory {
  CacheCategory { cache_name, remark }
}

// 白名单：cache_name 必须匹配实际 Redis key 前缀（SCAN 用 {cache_name}:* 模式）
pub const CACHE_LIST: &[CacheCategory] = &[
  cat(redis_keys::CAPTCHA_KEY_PREFIX, "验证码"),
  cat(redis_keys::ADMIN_TOKEN_PREFIX, "用户Token"),
  cat(redis_keys::ADMIN_TOKENS_PREFIX, "用户多会话Token"),
  cat(redis_keys::ADMIN_SESSION_TOKEN_PREFIX, "用户独立会话Token"),
  cat(redis_keys::ADMIN_VERSION_PREFIX, "Token版本号"),
  cat(redis_keys::ADMIN_NAME_PREFIX, "用户名缓存"),
  cat(redis_keys::ADMIN_NICK_NAME_PREFIX, "昵称缓存"),
  cat(redis_keys::ADMIN_DEPT_ID_PREFIX, "部门ID缓存"),
  cat(redis_keys::ADMIN_DEPT_NAME_PREFIX, "部门名缓存"),
  cat(redis_keys::ADMIN_PERMISSIONS_PREFIX, "用户权限"),
  cat(redis_keys::ADMIN_ROLE_KEYS_PREFIX, "角色标识"),
  cat(redis_keys::ADMIN_ROLES_PREFIX, "用户角色"),
  cat(redis_keys::ADMIN_ONLINE_KEY_PREFIX, "在线用户"),
  cat(redis_keys::ADMIN_LOGIN_ATTEMPTS_PREFIX, "登录失败计数"),
  cat(redis_keys::SYS_CONFIG_PREFIX, "系统配置缓存"),
  cat(redis_keys::SYS_DICT_PREFIX, "系统字典缓存"),
];

pub struct CacheService;

impl CacheService {
  pub fn get_names() -> &'static [CacheCategory] {
    CACHE_LIST
  }

  fn assert_cache_name(cache_name: &str) -> AppResult<()> {
    if CACHE_LIST.iter().any(|c| c.cache_name == cache_name) {
      Ok(())
    } else {
      Err(AppError::Forbidden("非法的缓存名称".into()))
    }
  }

  fn assert_cache_key(cache_key: &str) -> AppResult<()> {
    if CACHE_LIST
      .iter()
      .any(|c| cache_key.starts_with(&format!("{}:", c.cache_name)))
    {
      Ok(())
    } else {
      Err(AppError::Forbidden("非法的缓存键".into()))
    }
  }

  fn assert_cache_key_belongs(cache_name: &str, cache_key: &str) -> AppResult<()> {
    if cache_key.starts_with(&format!("{cache_name}:")) {
      Ok(())
    } else {
      Err(AppError::Forbidden("缓存键不属于该缓存名".into()))
    }
  }

  // scan 替代 KEYS（项目禁用 KEYS）
  async fn scan_keys(state: &AppState, pattern: &str) -> AppResult<Vec<String>> {
    let mut keys: Vec<String> = Vec::new();
    let mut stream = state.redis.next().scan_buffered(pattern, Some(100), None);
    while let Some(result) = stream.next().await {
      let key: fred::types::Key = result.cache_err()?;
      keys.push(key.as_str_lossy().to_string());
    }
    Ok(keys)
  }

  pub async fn get_keys(state: &AppState, cache_name: &str) -> AppResult<Vec<String>> {
    Self::assert_cache_name(cache_name)?;
    Self::scan_keys(state, &format!("{cache_name}:*")).await
  }

  // 按 key 类型读值：hash→hgetall、set→smembers、string→get
  pub async fn get_value(
    state: &AppState,
    cache_name: &str,
    cache_key: &str,
  ) -> AppResult<Value> {
    Self::assert_cache_name(cache_name)?;
    Self::assert_cache_key(cache_key)?;
    Self::assert_cache_key_belongs(cache_name, cache_key)?;
    let key_type: String = state.redis.r#type(cache_key).await.cache_err()?;
    let cache_value: Value = match key_type.as_str() {
      "hash" => {
        let map: std::collections::HashMap<String, String> =
          state.redis.hgetall(cache_key).await.cache_err()?;
        Value::String(serde_json::to_string(&map).unwrap_or_default())
      }
      "set" => {
        let members: Vec<String> = state.redis.smembers(cache_key).await.cache_err()?;
        json!(members)
      }
      "string" => {
        let v: Option<String> = state.redis.get(cache_key).await.cache_err()?;
        v.map(Value::String).unwrap_or(Value::Null)
      }
      _ => Value::Null,
    };
    Ok(json!({ "cacheValue": cache_value, "cacheName": cache_name, "cacheKey": cache_key }))
  }

  // 边扫边删
  pub async fn clear_cache_name(state: &AppState, cache_name: &str) -> AppResult<()> {
    Self::assert_cache_name(cache_name)?;
    let keys = Self::scan_keys(state, &format!("{cache_name}:*")).await?;
    if !keys.is_empty() {
      state.redis.del::<(), _>(keys).await.cache_err()?;
    }
    Ok(())
  }

  pub async fn clear_cache_key(state: &AppState, cache_key: &str) -> AppResult<()> {
    Self::assert_cache_key(cache_key)?;
    state.redis.del::<(), _>(cache_key).await.cache_err()?;
    Ok(())
  }

  pub async fn clear_cache_all(state: &AppState) -> AppResult<()> {
    for c in CACHE_LIST {
      Self::clear_cache_name(state, c.cache_name).await?;
    }
    Ok(())
  }

  // redis 信息（缓存监控仪表盘）
  pub async fn get_redis_info(state: &AppState) -> AppResult<Value> {
    let info: String = state.redis.info(None::<InfoKind>).await.cache_err()?;
    let parsed = parse_info(&info);
    let db_size: u64 = state.redis.dbsize().await.unwrap_or(0);
    let hits = parsed.get("keyspace_hits").cloned().unwrap_or_default();
    let misses = parsed.get("keyspace_misses").cloned().unwrap_or_default();
    Ok(json!({
      "dbSize": db_size,
      "commandStats": [
        { "name": "缓存命中成功", "value": hits },
        { "name": "缓存命中失败", "value": misses },
      ],
      "info": parsed,
    }))
  }
}

// redis INFO 文本 → 有序 map（跳过 # 注释与空行，按首个冒号分隔）
fn parse_info(info: &str) -> Map<String, Value> {
  let mut result = Map::new();
  for line in info.lines() {
    let trimmed = line.trim();
    if trimmed.is_empty() || trimmed.starts_with('#') {
      continue;
    }
    if let Some(idx) = trimmed.find(':') {
      result.insert(
        trimmed[..idx].to_string(),
        Value::String(trimmed[idx + 1..].to_string()),
      );
    }
  }
  result
}
