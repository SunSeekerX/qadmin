pub mod entities;
pub mod sender;
pub mod service;

use axum::extract::{Path, Query, State};
use axum::routing::{delete, get, post, put};
use axum::{Extension, Json, Router};
use sea_orm::*;
use serde::Deserialize;
use serde_json::Value;

use qadmin_core::auth::{perm, RouteMetadata};
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::pagination::PaginationParams;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

use entities::{sms_channel, sms_log, sms_template};
use service::{is_masked_or_empty, SmsService};

fn split_ids(s: &str) -> Vec<i64> {
  s.split(',').filter_map(|x| x.trim().parse().ok()).collect()
}

// ========== 渠道 ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ChannelListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub signature: Option<String>,
  pub status: Option<String>,
}

async fn channel_list(State(state): State<AppState>, Query(q): Query<ChannelListQuery>) -> AppResult<ApiResponse<PageData<sms_channel::Model>>> {
  let (rows, total) = SmsService::channel_list(&state, q.signature.as_deref(), q.status.as_deref(), q.pagination.offset(), q.pagination.limit()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

async fn channel_enabled_list(State(state): State<AppState>) -> AppResult<ApiResponse<Vec<Value>>> {
  Ok(ApiResponse::success(SmsService::channel_enabled_list(&state).await?))
}

async fn channel_detail(State(state): State<AppState>, Path(id): Path<i64>) -> AppResult<ApiResponse<Option<sms_channel::Model>>> {
  Ok(ApiResponse::success(SmsService::find_channel(&state, id).await?))
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ChannelBody {
  pub id: Option<i64>,
  pub signature: Option<String>,
  pub code: String,
  pub api_url: Option<String>,
  pub api_key: Option<String>,
  pub api_secret: Option<String>,
  pub status: Option<String>,
}

async fn add_channel(State(state): State<AppState>, Json(b): Json<ChannelBody>) -> AppResult<ApiResponse<()>> {
  let now = time_utils::now_utc();
  let m = sms_channel::ActiveModel {
    signature: Set(b.signature.unwrap_or_default()),
    code: Set(b.code),
    api_url: Set(b.api_url.unwrap_or_default()),
    api_key: Set(b.api_key.unwrap_or_default()),
    api_secret: Set(b.api_secret.unwrap_or_default()),
    status: Set(b.status.unwrap_or_else(|| "0".into())),
    create_time: Set(now),
    update_time: Set(now),
    create_by: Set(String::new()),
    update_by: Set(String::new()),
    remark: Set(Some(String::new())),
    ..Default::default()
  };
  sms_channel::Entity::insert(m).exec(&state.db_admin).await.map_err(|e| AppError::Database(e.to_string()))?;
  Ok(ApiResponse::ok_created())
}

async fn update_channel(State(state): State<AppState>, Json(b): Json<ChannelBody>) -> AppResult<ApiResponse<()>> {
  let id = b.id.ok_or_else(|| AppError::BadRequest("id 必填".into()))?;
  let exist = SmsService::find_channel(&state, id).await?.ok_or_else(|| AppError::BadRequest("渠道不存在".into()))?;
  let api_key = match &b.api_key {
    Some(v) if !is_masked_or_empty(v) => v.clone(),
    _ => exist.api_key.clone(),
  };
  let api_secret = match &b.api_secret {
    Some(v) if !is_masked_or_empty(v) => v.clone(),
    _ => exist.api_secret.clone(),
  };
  let mut active: sms_channel::ActiveModel = exist.into();
  if let Some(v) = b.signature { active.signature = Set(v); }
  active.code = Set(b.code);
  if let Some(v) = b.api_url { active.api_url = Set(v); }
  active.api_key = Set(api_key);
  active.api_secret = Set(api_secret);
  if let Some(v) = b.status { active.status = Set(v); }
  active.update_time = Set(time_utils::now_utc());
  active.update(&state.db_admin).await.map_err(|e| AppError::Database(e.to_string()))?;
  Ok(ApiResponse::ok())
}

async fn delete_channel(State(state): State<AppState>, Path(ids): Path<String>) -> AppResult<ApiResponse<()>> {
  SmsService::delete_channel(&state, split_ids(&ids)).await?;
  Ok(ApiResponse::ok())
}

// ========== 模板 ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TemplateListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub code: Option<String>,
  pub status: Option<String>,
}

async fn template_list(State(state): State<AppState>, Query(q): Query<TemplateListQuery>) -> AppResult<ApiResponse<PageData<sms_template::Model>>> {
  let (rows, total) = SmsService::template_list(&state, q.code.as_deref(), q.status.as_deref(), q.pagination.offset(), q.pagination.limit()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

async fn template_detail(State(state): State<AppState>, Path(id): Path<i64>) -> AppResult<ApiResponse<Option<sms_template::Model>>> {
  Ok(ApiResponse::success(SmsService::find_template(&state, id).await?))
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TemplateBody {
  pub id: Option<i64>,
  pub code: String,
  pub name: Option<String>,
  pub content: Option<String>,
  pub api_template_id: Option<String>,
  pub channel_id: Option<i32>,
  pub status: Option<String>,
}

async fn add_template(State(state): State<AppState>, Json(b): Json<TemplateBody>) -> AppResult<ApiResponse<()>> {
  if SmsService::template_code_exists(&state, &b.code).await? {
    return Err(AppError::BadRequest("模板编码已存在".into()));
  }
  let now = time_utils::now_utc();
  let m = sms_template::ActiveModel {
    code: Set(b.code),
    name: Set(b.name.unwrap_or_default()),
    content: Set(b.content.unwrap_or_default()),
    api_template_id: Set(b.api_template_id.unwrap_or_default()),
    channel_id: Set(b.channel_id.unwrap_or(0)),
    status: Set(b.status.unwrap_or_else(|| "0".into())),
    create_time: Set(now),
    update_time: Set(now),
    create_by: Set(String::new()),
    update_by: Set(String::new()),
    remark: Set(Some(String::new())),
    ..Default::default()
  };
  sms_template::Entity::insert(m).exec(&state.db_admin).await.map_err(|e| AppError::Database(e.to_string()))?;
  Ok(ApiResponse::ok_created())
}

async fn update_template(State(state): State<AppState>, Json(b): Json<TemplateBody>) -> AppResult<ApiResponse<()>> {
  let id = b.id.ok_or_else(|| AppError::BadRequest("id 必填".into()))?;
  let exist = SmsService::find_template(&state, id).await?.ok_or_else(|| AppError::BadRequest("模板不存在".into()))?;
  let mut active: sms_template::ActiveModel = exist.into();
  active.code = Set(b.code);
  if let Some(v) = b.name { active.name = Set(v); }
  if let Some(v) = b.content { active.content = Set(v); }
  if let Some(v) = b.api_template_id { active.api_template_id = Set(v); }
  if let Some(v) = b.channel_id { active.channel_id = Set(v); }
  if let Some(v) = b.status { active.status = Set(v); }
  active.update_time = Set(time_utils::now_utc());
  active.update(&state.db_admin).await.map_err(|e| AppError::Database(e.to_string()))?;
  Ok(ApiResponse::ok())
}

async fn delete_template(State(state): State<AppState>, Path(ids): Path<String>) -> AppResult<ApiResponse<()>> {
  SmsService::delete_template(&state, split_ids(&ids)).await?;
  Ok(ApiResponse::ok())
}

// ========== 日志 / 发送 ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct LogListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub mobile: Option<String>,
  pub send_status: Option<String>,
}

async fn log_list(State(state): State<AppState>, Query(q): Query<LogListQuery>) -> AppResult<ApiResponse<PageData<sms_log::Model>>> {
  let (rows, total) = SmsService::log_list(&state, q.mobile.as_deref(), q.send_status.as_deref(), q.pagination.offset(), q.pagination.limit()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct SendBody {
  pub mobile: String,
  pub template_code: String,
  pub params: Option<Value>,
}

async fn send_test(State(state): State<AppState>, Json(b): Json<SendBody>) -> AppResult<ApiResponse<Value>> {
  let params = b.params.unwrap_or(Value::Null);
  let result = SmsService::send_sms(&state, &b.mobile, &b.template_code, &params).await?;
  Ok(ApiResponse::success(result))
}

// 路由，对齐 NestJS SmsController（/system/sms）
pub fn routes(state: AppState) -> Router {
  let meta = |p: &str| Extension(RouteMetadata { required_perms: Some(perm(p)), ..Default::default() });
  Router::new()
    // 渠道
    .merge(Router::new().route("/system/sms/channel/list", get(channel_list)).route_layer(meta("system:sms-channel:query")))
    .merge(Router::new().route("/system/sms/channel/enabled-list", get(channel_enabled_list)))
    .merge(Router::new().route("/system/sms/channel/{id}", get(channel_detail)).route_layer(meta("system:sms-channel:query")))
    .merge(Router::new().route("/system/sms/channel", post(add_channel)).route_layer(meta("system:sms-channel:add")))
    .merge(Router::new().route("/system/sms/channel", put(update_channel)).route_layer(meta("system:sms-channel:edit")))
    .merge(Router::new().route("/system/sms/channel/{id}", delete(delete_channel)).route_layer(meta("system:sms-channel:remove")))
    // 模板
    .merge(Router::new().route("/system/sms/template/list", get(template_list)).route_layer(meta("system:sms-template:query")))
    .merge(Router::new().route("/system/sms/template/{id}", get(template_detail)).route_layer(meta("system:sms-template:query")))
    .merge(Router::new().route("/system/sms/template", post(add_template)).route_layer(meta("system:sms-template:add")))
    .merge(Router::new().route("/system/sms/template", put(update_template)).route_layer(meta("system:sms-template:edit")))
    .merge(Router::new().route("/system/sms/template/{id}", delete(delete_template)).route_layer(meta("system:sms-template:remove")))
    // 日志 / 发送
    .merge(Router::new().route("/system/sms/log/list", get(log_list)).route_layer(meta("system:sms-log:query")))
    .merge(Router::new().route("/system/sms/send-test", post(send_test)).route_layer(meta("system:sms-template:edit")))
    .with_state(state)
}
