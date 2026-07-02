use axum::extract::{Path, Query, State};
use axum::{Extension, Json};
use sea_orm::Set;
use serde::Deserialize;
use serde_json::{json, Value};

use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::pagination::PaginationParams;
use qadmin_core::redis_keys;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;
use fred::prelude::*;

use crate::entities::{mail_account, mail_log, mail_template};
use crate::service::MailService;

fn split_ids(s: &str) -> Vec<i64> {
  s.split(',').filter_map(|x| x.trim().parse().ok()).collect()
}

async fn user_name(state: &AppState, user_id: i64) -> String {
  state
    .redis
    .get::<Option<String>, _>(&redis_keys::admin_name(user_id))
    .await
    .unwrap_or(None)
    .unwrap_or_else(|| "admin".to_string())
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct AccountListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub mail: Option<String>,
  pub status: Option<String>,
}

pub async fn account_list(State(state): State<AppState>, Query(q): Query<AccountListQuery>) -> AppResult<ApiResponse<PageData<mail_account::Model>>> {
  let (rows, total) = MailService::account_list(&state, q.mail.as_deref(), q.status.as_deref(), q.pagination.offset(), q.pagination.limit()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

pub async fn account_enabled_list(State(state): State<AppState>) -> AppResult<ApiResponse<Vec<Value>>> {
  Ok(ApiResponse::success(MailService::account_enabled_list(&state).await?))
}

pub async fn account_detail(State(state): State<AppState>, Path(id): Path<i64>) -> AppResult<ApiResponse<Option<mail_account::Model>>> {
  Ok(ApiResponse::success(MailService::find_account(&state, id).await?))
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct AccountBody {
  pub id: Option<i64>,
  pub name: Option<String>,
  pub mail: String,
  pub username: Option<String>,
  pub password: Option<String>,
  pub host: Option<String>,
  pub port: Option<i32>,
  pub ssl: Option<String>,
  pub status: Option<String>,
}

pub async fn add_account(State(state): State<AppState>, Extension(user): Extension<CurrentUser>, Json(b): Json<AccountBody>) -> AppResult<ApiResponse<()>> {
  let op = user_name(&state, user.user_id).await;
  let model = mail_account::ActiveModel {
    name: Set(b.name.unwrap_or_default()),
    mail: Set(b.mail),
    username: Set(b.username.unwrap_or_default()),
    password: Set(b.password.unwrap_or_default()),
    host: Set(b.host.unwrap_or_default()),
    port: Set(b.port.unwrap_or(465)),
    ssl: Set(b.ssl.unwrap_or_else(|| "1".into())),
    status: Set(b.status.unwrap_or_else(|| "0".into())),
    remark: Set(Some(String::new())),
    ..Default::default()
  };
  MailService::add_account(&state, model, &op).await?;
  Ok(ApiResponse::ok_created())
}

pub async fn update_account(State(state): State<AppState>, Extension(user): Extension<CurrentUser>, Json(b): Json<AccountBody>) -> AppResult<ApiResponse<()>> {
  let id = b.id.ok_or_else(|| AppError::BadRequest("id 必填".into()))?;
  let op = user_name(&state, user.user_id).await;
  MailService::update_account(&state, id, b.name.unwrap_or_default(), b.mail, b.username.unwrap_or_default(), b.password.unwrap_or_default(), b.host.unwrap_or_default(), b.port.unwrap_or(465), b.ssl.unwrap_or_else(|| "1".into()), b.status.unwrap_or_else(|| "0".into()), &op).await?;
  Ok(ApiResponse::ok())
}

pub async fn delete_account(State(state): State<AppState>, Path(ids): Path<String>) -> AppResult<ApiResponse<()>> {
  MailService::delete_account(&state, split_ids(&ids)).await?;
  Ok(ApiResponse::ok())
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TemplateListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub code: Option<String>,
  pub status: Option<String>,
}

pub async fn template_list(State(state): State<AppState>, Query(q): Query<TemplateListQuery>) -> AppResult<ApiResponse<PageData<mail_template::Model>>> {
  let (rows, total) = MailService::template_list(&state, q.code.as_deref(), q.status.as_deref(), q.pagination.offset(), q.pagination.limit()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

pub async fn template_detail(State(state): State<AppState>, Path(id): Path<i64>) -> AppResult<ApiResponse<Option<mail_template::Model>>> {
  Ok(ApiResponse::success(MailService::find_template(&state, id).await?))
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TemplateBody {
  pub id: Option<i64>,
  pub code: String,
  pub name: Option<String>,
  pub nickname: Option<String>,
  pub title: Option<String>,
  pub content: Option<String>,
  pub account_id: Option<i32>,
  pub status: Option<String>,
}

pub async fn add_template(State(state): State<AppState>, Extension(user): Extension<CurrentUser>, Json(b): Json<TemplateBody>) -> AppResult<ApiResponse<()>> {
  let op = user_name(&state, user.user_id).await;
  let code = b.code.clone();
  let model = mail_template::ActiveModel {
    code: Set(b.code),
    name: Set(b.name.unwrap_or_default()),
    nickname: Set(b.nickname.unwrap_or_default()),
    title: Set(b.title.unwrap_or_default()),
    content: Set(b.content.unwrap_or_default()),
    account_id: Set(b.account_id.unwrap_or(0)),
    status: Set(b.status.unwrap_or_else(|| "0".into())),
    remark: Set(Some(String::new())),
    ..Default::default()
  };
  MailService::add_template(&state, model, &code, &op).await?;
  Ok(ApiResponse::ok_created())
}

pub async fn update_template(State(state): State<AppState>, Extension(user): Extension<CurrentUser>, Json(b): Json<TemplateBody>) -> AppResult<ApiResponse<()>> {
  let id = b.id.ok_or_else(|| AppError::BadRequest("id 必填".into()))?;
  let op = user_name(&state, user.user_id).await;
  MailService::update_template(&state, id, b.code, b.name.unwrap_or_default(), b.nickname.unwrap_or_default(), b.title.unwrap_or_default(), b.content.unwrap_or_default(), b.account_id.unwrap_or(0), b.status.unwrap_or_else(|| "0".into()), &op).await?;
  Ok(ApiResponse::ok())
}

pub async fn delete_template(State(state): State<AppState>, Path(ids): Path<String>) -> AppResult<ApiResponse<()>> {
  MailService::delete_template(&state, split_ids(&ids)).await?;
  Ok(ApiResponse::ok())
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct LogListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub to_mail: Option<String>,
  pub send_status: Option<String>,
}

pub async fn log_list(State(state): State<AppState>, Query(q): Query<LogListQuery>) -> AppResult<ApiResponse<PageData<mail_log::Model>>> {
  let (rows, total) = MailService::log_list(&state, q.to_mail.as_deref(), q.send_status.as_deref(), q.pagination.offset(), q.pagination.limit()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct SendTestBody {
  pub to: String,
  pub template_code: String,
  pub params: Option<Value>,
}

pub async fn send_test(State(state): State<AppState>, Json(b): Json<SendTestBody>) -> AppResult<ApiResponse<Value>> {
  let result = MailService::send(&state, &b.to, &b.template_code, b.params.as_ref()).await?;
  Ok(ApiResponse::success(json!({ "success": result.success, "error": result.error })))
}
