use axum::extract::{Path, Query, State};
use fred::prelude::*;
use tokio_stream::StreamExt;

use qadmin_core::error::{AppResult, IntoCacheError};
use qadmin_core::redis_keys;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;
use qadmin_mod_system::login_service::LoginService;

use crate::monitor_dto::{OnlineListQuery, OnlineUser};

pub struct OnlineService;

impl OnlineService {
  // 从 Redis 扫描在线用户（对齐 NestJS mon_online.service.ts:list）
  // 扫描所有 qadmin:admin:online:* key，逐个 GET 读取 JSON，过滤后返回
  pub async fn list(state: &AppState, query: &OnlineListQuery) -> AppResult<Vec<OnlineUser>> {
    let pattern = redis_keys::admin_online_scan_all();
    let mut scanned_keys: Vec<String> = Vec::new();
    let mut stream = state.redis.next().scan_buffered(pattern, None, None);
    while let Some(result) = stream.next().await {
      let key: Key = result.cache_err()?;
      scanned_keys.push(key.as_str_lossy().to_string());
    }

    let mut users = Vec::new();
    for key_str in &scanned_keys {
      // 直接 GET 每个扫到的 key（不管是旧单键还是 session 粒度 key）
      // 同一 pipeline 里追加 TTL 取会话剩余有效期，不另开一轮 Redis 往返
      let pipe = state.redis.next().pipeline();
      let _: Result<(), _> = pipe.get(key_str).await;
      let _: Result<(), _> = pipe.ttl(key_str).await;
      let (raw, ttl) = pipe.all::<(Option<String>, i64)>().await.cache_err()?;
      let Some(json_str) = raw else { continue };
      let Ok(val) = serde_json::from_str::<serde_json::Value>(&json_str) else { continue };

      let user_name = val.get("userName").and_then(|v| v.as_str()).unwrap_or("").to_string();
      let dept_name = val.get("deptName").and_then(|v| v.as_str()).unwrap_or("").to_string();
      let ipaddr = val.get("ipaddr").and_then(|v| v.as_str()).unwrap_or("").to_string();

      if let Some(ref filter_name) = query.user_name {
        if !user_name.contains(filter_name.as_str()) { continue; }
      }
      if let Some(ref filter_ip) = query.ipaddr {
        if !ipaddr.contains(filter_ip.as_str()) { continue; }
      }

      // tokenId 优先从 JSON 取（新格式写入时已设），回退到 key 本身
      let token_id = val.get("tokenId").and_then(|v| v.as_str()).unwrap_or(key_str).to_string();

      // TTL 负值两种：-1 无过期时间、-2 恰在 GET 与 TTL 之间过期；后者 GET 既已拿到值，按 0 表达"即将失效"
      let expire_sec = if ttl == -2 { 0 } else { ttl };
      // 格式对齐同记录的 loginTime（UTC 裸串，前端按 UTC 解析后转业务时区）
      let expire_time = if expire_sec >= 0 {
        (qadmin_core::time_utils::now_utc() + chrono::Duration::seconds(expire_sec)).format("%Y-%m-%dT%H:%M:%S").to_string()
      } else {
        String::new()
      };

      users.push(OnlineUser {
        token_id,
        user_name,
        dept_name,
        ipaddr,
        login_location: val.get("loginLocation").and_then(|v| v.as_str()).unwrap_or("").to_string(),
        browser: val.get("browser").and_then(|v| v.as_str()).unwrap_or("").to_string(),
        os: val.get("os").and_then(|v| v.as_str()).unwrap_or("").to_string(),
        login_time: val.get("loginTime").and_then(|v| v.as_str()).unwrap_or("").to_string(),
        expire_sec,
        expire_time,
      });
    }

    Ok(users)
  }

  // 强退用户（对齐 NestJS mon_online.service.ts:forceLogout）
  // 新格式: token_key 以 "qadmin:admin:online:" 开头，直接当 Redis key 处理
  // 旧格式: token_key 是纯数字 userId，清该用户所有会话
  pub async fn force_logout(state: &AppState, token_key: &str) -> AppResult<()> {
    const ONLINE_PREFIX: &str = redis_keys::ADMIN_ONLINE_PREFIX;

    if token_key.starts_with(ONLINE_PREFIX) {
      // 从 key 中提取 userId（第 4 段: qadmin:admin:online:{userId}:{sessionId}）
      let parts: Vec<&str> = token_key.splitn(5, ':').collect();
      let user_id: i64 = parts.get(3)
        .and_then(|s| s.parse().ok())
        .ok_or_else(|| qadmin_core::error::AppError::BadRequest("无效的 tokenKey".into()))?;

      let sid = parts.get(4).copied();
      let raw: Option<String> = state.redis.get(token_key).await.cache_err()?;
      let Some(json_str) = raw else {
        // 在线缓存已清理时，仍可精确撤销该设备的独立凭据。
        if let Some(sid) = sid {
          state.redis.del::<(), _>(redis_keys::admin_session_token(user_id, sid)).await.cache_err()?;
        }
        return Ok(());
      };
      let val: serde_json::Value = serde_json::from_str(&json_str)
        .map_err(|_| qadmin_core::error::AppError::BadRequest("在线记录格式异常".into()))?;
      if let Some(jwt_token) = val.get("jwtToken").and_then(|v| v.as_str()) {
        LoginService::revoke_session(state, user_id, sid, jwt_token).await?;
      } else {
        state.redis.del::<(), _>(token_key).await.cache_err()?;
      }
    } else {
      // 旧格式兼容：token_key 是纯 userId，清除该用户所有会话
      let user_id: i64 = token_key.parse().map_err(|_| {
        qadmin_core::error::AppError::BadRequest(format!("无效的用户ID: {token_key}"))
      })?;
      LoginService::clear_sessions(state, user_id).await?;
    }
    Ok(())
  }
}

// ========== HTTP Handlers ==========

pub async fn list_handler(
  State(state): State<AppState>,
  Query(query): Query<OnlineListQuery>,
) -> AppResult<ApiResponse<PageData<OnlineUser>>> {
  let result = OnlineService::list(&state, &query).await?;
  let total = result.len() as u64;
  Ok(ApiResponse::success(PageData::new(result, total)))
}

pub async fn force_logout_handler(
  State(state): State<AppState>,
  Path(token_id): Path<String>,
) -> AppResult<ApiResponse<()>> {
  OnlineService::force_logout(&state, &token_id).await?;
  Ok(ApiResponse::ok())
}
