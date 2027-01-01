// TLS 指纹配置文件 Handler
// 对标 NestJS: proxy_pool tls profile endpoints

use axum::extract::{Path, State};
use axum::{Extension, Json};
use serde::Serialize;
use sea_orm::*;
use validator::Validate;

use fred::prelude::*;

use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;
use qadmin_middleware::auth_cache::get_admin_user_name as get_user_name;
use qadmin_mod_base_tenant::tenant_context;

use std::sync::Arc;

use crate::entities::biz_tls_fingerprint_profile;
use crate::proxy_pool_sync::ProxyPoolState;
use crate::proxy_dto::*;
use crate::proxy_service::{tenant_filter, config_filter, tls_read_filter, validate_transport_profile};

type TlsProfileModel = biz_tls_fingerprint_profile::Model;

// ========== TLS Profile CRUD ==========

// GET /proxy/tls-profiles/list
pub async fn list(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<PageData<TlsProfileModel>>> {
  let profiles = biz_tls_fingerprint_profile::Entity::find()
    .filter(tls_read_filter())
    .order_by_asc(biz_tls_fingerprint_profile::Column::Sort)
    .order_by_asc(biz_tls_fingerprint_profile::Column::Id)
    .all(&state.db_admin)
    .await
    .db_err()?;
  let total = profiles.len() as u64;
  Ok(ApiResponse::success(PageData::new(profiles, total)))
}

// GET /proxy/tls-profiles/:id
pub async fn get_by_id(
  State(state): State<AppState>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<TlsProfileModel>> {
  let profile = biz_tls_fingerprint_profile::Entity::find_by_id(id)
    .filter(tls_read_filter())
    .one(&state.db_admin)
    .await
    .db_err()?
    .ok_or_else(|| qadmin_core::i18n::biz("NOT_FOUND", None))?;
  Ok(ApiResponse::success(profile))
}

// POST /proxy/tls-profiles
pub async fn create(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<CreateTlsProfileBody>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let create_by = get_user_name(&state, user.user_id).await;
  let now = time_utils::now_utc();

  let model = biz_tls_fingerprint_profile::ActiveModel {
    tenant_id: Set(tenant_context::tenant_for_insert()),
    name: Set(body.name),
    description: Set(body.description),
    ciphers: Set(body.ciphers),
    ecdh_curve: Set(body.ecdh_curve),
    sigalgs: Set(body.sigalgs),
    alpn_protocols: Set(normalize_alpn_protocols(body.alpn_protocols)),
    min_version: Set(body.min_version),
    max_version: Set(body.max_version),
    enable_grease: Set(body.enable_grease.unwrap_or(0)),
    cipher_suites_raw: Set(u16_vec_to_json(body.cipher_suites_raw)),
    curves_raw: Set(u16_vec_to_json(body.curves_raw)),
    point_formats: Set(u16_vec_to_json(body.point_formats)),
    signature_algs_raw: Set(u16_vec_to_json(body.signature_algs_raw)),
    supported_versions: Set(u16_vec_to_json(body.supported_versions)),
    key_share_groups: Set(u16_vec_to_json(body.key_share_groups)),
    psk_modes: Set(u16_vec_to_json(body.psk_modes)),
    extensions: Set(u16_vec_to_json(body.extensions)),
    is_builtin: Set(0),
    status: Set(1),
    sort: Set(0),
    create_by: Set(create_by.clone()),
    update_by: Set(create_by),
    create_time: Set(now),
    update_time: Set(now),
    remark: Set(String::new()),
    ..Default::default()
  };

  let result = biz_tls_fingerprint_profile::Entity::insert(model)
    .exec(&state.db_admin)
    .await
    .db_err()?;

  notify_tls_fp_changed(&state.redis).await;

  Ok(ApiResponse::success_with_msg(
    serde_json::json!({ "id": result.last_insert_id, "message": "创建成功" }),
    "创建成功",
  ))
}

// PUT /proxy/tls-profiles/:id
pub async fn update(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Path(id): Path<i32>,
  Json(body): Json<UpdateTlsProfileBody>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let profile = biz_tls_fingerprint_profile::Entity::find_by_id(id)
    .filter(tenant_filter(biz_tls_fingerprint_profile::Column::TenantId))
    .one(&state.db_admin)
    .await
    .db_err()?
    .ok_or_else(|| qadmin_core::i18n::biz("NOT_FOUND", None))?;

  let update_by = get_user_name(&state, user.user_id).await;
  let now = time_utils::now_utc();
  let mut active: biz_tls_fingerprint_profile::ActiveModel = profile.into();

  if let Some(name) = body.name {
    active.name = Set(name);
  }
  if let Some(description) = body.description {
    active.description = Set(description);
  }
  if let Some(ciphers) = body.ciphers {
    active.ciphers = Set(ciphers);
  }
  if let Some(ecdh_curve) = body.ecdh_curve {
    active.ecdh_curve = Set(ecdh_curve);
  }
  if let Some(sigalgs) = body.sigalgs {
    active.sigalgs = Set(sigalgs);
  }
  if let Some(alpn_protocols) = body.alpn_protocols {
    active.alpn_protocols = Set(normalize_alpn_protocols(alpn_protocols));
  }
  if let Some(min_version) = body.min_version {
    active.min_version = Set(min_version);
  }
  if let Some(max_version) = body.max_version {
    active.max_version = Set(max_version);
  }
  if let Some(enable_grease) = body.enable_grease {
    active.enable_grease = Set(enable_grease);
  }
  if let Some(val) = body.cipher_suites_raw {
    active.cipher_suites_raw = Set(u16_vec_to_json(val));
  }
  if let Some(val) = body.curves_raw {
    active.curves_raw = Set(u16_vec_to_json(val));
  }
  if let Some(val) = body.point_formats {
    active.point_formats = Set(u16_vec_to_json(val));
  }
  if let Some(val) = body.signature_algs_raw {
    active.signature_algs_raw = Set(u16_vec_to_json(val));
  }
  if let Some(val) = body.supported_versions {
    active.supported_versions = Set(u16_vec_to_json(val));
  }
  if let Some(val) = body.key_share_groups {
    active.key_share_groups = Set(u16_vec_to_json(val));
  }
  if let Some(val) = body.psk_modes {
    active.psk_modes = Set(u16_vec_to_json(val));
  }
  if let Some(val) = body.extensions {
    active.extensions = Set(u16_vec_to_json(val));
  }
  if let Some(status) = body.status {
    active.status = Set(status);
  }
  if let Some(sort) = body.sort {
    active.sort = Set(sort);
  }
  active.update_by = Set(update_by);
  active.update_time = Set(now);

  active.update(&state.db_admin).await.db_err()?;

  notify_tls_fp_changed(&state.redis).await;

  Ok(ApiResponse::success_with_msg(
    serde_json::json!({ "message": "更新成功" }),
    "Ok",
  ))
}

// DELETE /proxy/tls-profiles/:id
pub async fn delete(
  State(state): State<AppState>,
  Path(id): Path<i32>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let profile = biz_tls_fingerprint_profile::Entity::find_by_id(id)
    .filter(tenant_filter(biz_tls_fingerprint_profile::Column::TenantId))
    .one(&state.db_admin).await.db_err()?
    .ok_or_else(|| qadmin_core::i18n::biz("NOT_FOUND", None))?;
  if profile.is_builtin == 1 { return Err(AppError::Forbidden("内置 TLS 配置不可删除".into())); }
  biz_tls_fingerprint_profile::Entity::delete_many()
    .filter(biz_tls_fingerprint_profile::Column::Id.eq(id))
    .filter(tenant_filter(biz_tls_fingerprint_profile::Column::TenantId))
    .exec(&state.db_admin)
    .await
    .db_err()?;

  notify_tls_fp_changed(&state.redis).await;

  Ok(ApiResponse::success_with_msg(
    serde_json::json!({ "message": "删除成功" }),
    "Ok",
  ))
}

// POST /proxy/tls-profiles/test
pub async fn test_profile(
  Json(body): Json<TestTlsProfileBody>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let raw_host = body.host.as_deref().unwrap_or("").trim();
  if raw_host.is_empty() {
    return Err(AppError::Validation("host 不能为空".to_string()));
  }
  let port = body.port.unwrap_or(443);
  if port == 0 {
    return Err(AppError::Validation("port 必须在 1-65535 之间".to_string()));
  }

  let (clean_host, addrs) = qadmin_core::ssrf_guard::resolve_and_validate_host(raw_host, port)
    .await
    .map_err(AppError::BadRequest)?;

  let url_host = if clean_host.contains(':') {
    format!("[{clean_host}]")
  } else {
    clean_host.clone()
  };
  let target = format!("https://{url_host}:{port}");

  let mut builder = reqwest::Client::builder()
    .timeout(std::time::Duration::from_secs(10))
    .redirect(reqwest::redirect::Policy::none())
    .no_proxy();
  if clean_host.parse::<std::net::IpAddr>().is_err() {
    builder = builder.resolve_to_addrs(&clean_host, &addrs);
  }
  let client = builder
    .build()
    .map_err(|e| AppError::Internal(format!("HTTP client 创建失败: {e}")))?;

  let start = std::time::Instant::now();
  match client.get(target).send().await {
    Ok(resp) => {
      let latency_ms = start.elapsed().as_millis();
      let version = format!("{:?}", resp.version());
      Ok(ApiResponse::success(serde_json::json!({
        "success": true,
        "protocol": version,
        "cipher": "negotiated",
        "tlsVersion": version,
        "authorized": true,
        "latencyMs": latency_ms,
        "status": resp.status().as_u16(),
      })))
    }
    Err(e) => {
      let latency_ms = start.elapsed().as_millis();
      let error_msg = if e.is_timeout() { "Connection timeout".to_string() } else { e.to_string() };
      Ok(ApiResponse::success(serde_json::json!({
        "success": false,
        "protocol": "error",
        "cipher": "error",
        "tlsVersion": "error",
        "authorized": false,
        "error": error_msg,
        "latencyMs": latency_ms,
      })))
    }
  }
}

// ========== Transport Config ==========

// GET /proxy/config/transport
pub async fn get_transport_config(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<TransportConfig>> {
  use crate::entities::biz_proxy_config;

  let row = biz_proxy_config::Entity::find()
    .filter(config_filter())
    .filter(biz_proxy_config::Column::ConfigKey.eq("transport"))
    .one(&state.db_admin)
    .await
    .db_err()?;

  match row {
    Some(r) => {
      if let Some(ref json_val) = r.config_json {
        let config: TransportConfig =
          serde_json::from_value(json_val.clone()).unwrap_or_default();
        Ok(ApiResponse::success(config))
      } else {
        Ok(ApiResponse::success(TransportConfig::default()))
      }
    }
    None => Ok(ApiResponse::success(TransportConfig::default())),
  }
}

// PUT /proxy/config/transport
pub async fn update_transport_config(
  State(state): State<AppState>,
  Extension(proxy_pool): Extension<Arc<ProxyPoolState>>,
  Json(body): Json<UpdateTransportConfigBody>,
) -> AppResult<ApiResponse<TransportConfig>> {
  use crate::entities::biz_proxy_config;

  let mut config_json = {
    let row = biz_proxy_config::Entity::find()
      .filter(config_filter())
      .filter(biz_proxy_config::Column::ConfigKey.eq("transport"))
      .one(&state.db_admin)
      .await
      .db_err()?;
    match row {
      Some(r) => r.config_json.unwrap_or_else(|| serde_json::json!({})),
      None => serde_json::json!({}),
    }
  };

  if !config_json.is_object() {
    config_json = serde_json::json!({});
  }
  set_transport_field(&mut config_json, "tcpNoDelay", body.tcp_no_delay);
  set_transport_field(&mut config_json, "tcpKeepAlive", body.tcp_keep_alive);
  set_transport_field(&mut config_json, "tcpKeepAliveInitialDelay", body.tcp_keep_alive_initial_delay);
  set_transport_field(&mut config_json, "connections", body.connections);
  set_transport_field(&mut config_json, "pipelining", body.pipelining);
  set_transport_field(&mut config_json, "allowH2", body.allow_h2);
  set_transport_field(&mut config_json, "keepAliveTimeout", body.keep_alive_timeout);
  set_transport_field(&mut config_json, "keepAliveMaxTimeout", body.keep_alive_max_timeout);
  set_transport_field(&mut config_json, "headersTimeout", body.headers_timeout);
  set_transport_field(&mut config_json, "bodyTimeout", body.body_timeout);
  set_transport_field(&mut config_json, "socksTimeout", body.socks_timeout);
  set_transport_field(&mut config_json, "maxCachedSessions", body.max_cached_sessions);
  set_transport_field(&mut config_json, "tlsFingerprintProfileId", body.tls_fingerprint_profile_id);
  let config = serde_json::from_value::<TransportConfig>(config_json.clone()).unwrap_or_default();
  validate_transport_profile(&state, Some(&config_json)).await?;
  let now = time_utils::now_utc();

  let existing = biz_proxy_config::Entity::find()
    .filter(config_filter())
    .filter(biz_proxy_config::Column::ConfigKey.eq("transport"))
    .one(&state.db_admin)
    .await
    .db_err()?;

  match existing {
    Some(row) => {
      let mut active: biz_proxy_config::ActiveModel = row.into();
      active.config_json = Set(Some(config_json.clone()));
      active.update_time = Set(now);
      active.update(&state.db_admin).await.db_err()?;
    }
    None => {
      let model = biz_proxy_config::ActiveModel {
        tenant_id: Set(tenant_context::tenant_for_insert()),
        config_key: Set("transport".to_string()),
        config_value: Set(None),
        description: Set(Some("传输层配置".to_string())),
        config_json: Set(Some(config_json)),
        create_time: Set(now),
        update_time: Set(now),
        ..Default::default()
      };
      biz_proxy_config::Entity::insert(model)
        .exec(&state.db_admin)
        .await
        .db_err()?;
    }
  }

  // 写库成功后发配置变更事件（INCR 版本号 + PUBLISH），让其他后端 L1 及时刷新
  // 对齐 NestJS proxy_pool.service.ts:1583-1584 invalidateAllAgents()+publishConfigChanged()
  // Rust 无 undici agent 池缓存（NestJS 特有），故无 agent 失效动作，只发事件
  proxy_pool.notify_config_changed().await;

  Ok(ApiResponse::success(config))
}

// ========== 辅助 ==========

// CRUD 成功后通知：INCR 版本号 + PUBLISH 新版本号字符串
// 对齐 NestJS tls_fingerprint.service.ts notifyChanged，让其他 worker/后端实例感知变化
async fn notify_tls_fp_changed(redis: &fred::clients::Pool) {
  use fred::interfaces::PubsubInterface;

  // unwrap_or(1) 仅用于 Redis 缺席兜底（运行态可丢，非配置默认值），对齐 proxy_pool sync_single_proxy_config
  let version: u64 = redis.incr(crate::redis_keys::tls_fp_version()).await.unwrap_or(1);
  let _: Result<i64, _> = redis.next().publish(crate::redis_keys::tls_fp_changed_channel(), version.to_string().as_str()).await;
}

fn u16_vec_to_json(val: Option<Vec<u16>>) -> Option<serde_json::Value> {
  val.map(|v| serde_json::to_value(v).unwrap())
}

fn normalize_alpn_protocols(value: Option<serde_json::Value>) -> Option<serde_json::Value> {
  match value {
    Some(serde_json::Value::Array(items)) => Some(serde_json::Value::Array(items)),
    Some(serde_json::Value::String(text)) => {
      let items = text
        .split(',')
        .map(str::trim)
        .filter(|item| !item.is_empty())
        .map(|item| serde_json::Value::String(item.to_string()))
        .collect::<Vec<_>>();
      Some(serde_json::Value::Array(items))
    }
    _ => None,
  }
}

fn set_transport_field<T: Serialize>(config: &mut serde_json::Value, key: &str, value: Option<Option<T>>) {
  if let Some(map) = config.as_object_mut() {
    match value {
      Some(Some(value)) => {
        if let Ok(json_value) = serde_json::to_value(value) {
          map.insert(key.to_string(), json_value);
        }
      }
      Some(None) => {
        map.remove(key);
      }
      None => {}
    }
  }
}
