// 站内信模块，对齐 NestJS notify。两表全局共享
pub mod entities {
  use sea_orm::entity::prelude::*;
  use serde::{Deserialize, Serialize};

  pub mod notify_template {
    use super::*;

    #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
    #[sea_orm(table_name = "notify_template")]
    #[serde(rename_all = "camelCase")]
    pub struct Model {
      #[sea_orm(primary_key)]
      pub id: i64,
      #[sea_orm(column_type = "String(StringLen::N(64))")]
      pub name: String,
      #[sea_orm(column_type = "String(StringLen::N(64))")]
      pub code: String,
      #[sea_orm(column_type = "String(StringLen::N(64))")]
      pub nickname: String,
      #[sea_orm(column_type = "Text")]
      pub content: String,
      #[sea_orm(column_type = "String(StringLen::N(32))")]
      pub r#type: String,
      #[sea_orm(column_type = "Char(Some(1))")]
      pub status: String,
      pub create_time: DateTime,
      pub update_time: DateTime,
      #[sea_orm(column_type = "String(StringLen::N(30))")]
      pub create_by: String,
      #[sea_orm(column_type = "String(StringLen::N(30))")]
      pub update_by: String,
      #[sea_orm(column_type = "String(StringLen::N(255))", nullable)]
      pub remark: Option<String>,
    }

    #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
    pub enum Relation {}
    impl ActiveModelBehavior for ActiveModel {}
  }

  pub mod notify_message {
    use super::*;

    #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
    #[sea_orm(table_name = "notify_message")]
    #[serde(rename_all = "camelCase")]
    pub struct Model {
      #[sea_orm(primary_key)]
      pub id: i64,
      pub user_id: i32,
      pub template_id: i32,
      #[sea_orm(column_type = "String(StringLen::N(64))")]
      pub template_code: String,
      #[sea_orm(column_type = "String(StringLen::N(64))")]
      pub template_nickname: String,
      #[sea_orm(column_type = "Text")]
      pub template_content: String,
      #[sea_orm(column_type = "String(StringLen::N(32))")]
      pub template_type: String,
      #[sea_orm(column_type = "Char(Some(1))")]
      pub read_status: String,
      pub read_time: Option<DateTime>,
      pub create_time: DateTime,
      pub update_time: DateTime,
      #[sea_orm(column_type = "String(StringLen::N(30))")]
      pub create_by: String,
      #[sea_orm(column_type = "String(StringLen::N(30))")]
      pub update_by: String,
      #[sea_orm(column_type = "String(StringLen::N(255))", nullable)]
      pub remark: Option<String>,
    }

    #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
    pub enum Relation {}
    impl ActiveModelBehavior for ActiveModel {}
  }
}

pub mod service;

use axum::extract::{Path, Query, State};
use axum::routing::{delete, get, post, put};
use axum::{Extension, Json, Router};
use serde::Deserialize;
use serde_json::Value;

use qadmin_core::auth::{perm, CurrentUser, RouteMetadata};
use qadmin_core::error::AppResult;
use qadmin_core::pagination::PaginationParams;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;

use entities::{notify_message, notify_template};
use service::NotifyService;

// ========== 模板 ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TemplateListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub name: Option<String>,
  pub code: Option<String>,
  pub status: Option<String>,
}

async fn template_list(State(state): State<AppState>, Query(q): Query<TemplateListQuery>) -> AppResult<ApiResponse<PageData<notify_template::Model>>> {
  let (rows, total) = NotifyService::template_list(&state, q.name.as_deref(), q.code.as_deref(), q.status.as_deref(), q.pagination.offset(), q.pagination.limit()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

async fn template_detail(State(state): State<AppState>, Path(id): Path<i64>) -> AppResult<ApiResponse<Option<notify_template::Model>>> {
  Ok(ApiResponse::success(NotifyService::find_template(&state, id).await?))
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TemplateBody {
  pub id: Option<i64>,
  pub name: Option<String>,
  pub code: String,
  pub nickname: Option<String>,
  pub content: Option<String>,
  pub r#type: Option<String>,
  pub status: Option<String>,
}

async fn add_template(State(state): State<AppState>, Extension(user): Extension<CurrentUser>, Json(b): Json<TemplateBody>) -> AppResult<ApiResponse<()>> {
  let op = NotifyService::user_name(&state, user.user_id).await;
  NotifyService::add_template(&state, b, &op).await?;
  Ok(ApiResponse::ok_created())
}

async fn update_template(State(state): State<AppState>, Extension(user): Extension<CurrentUser>, Json(b): Json<TemplateBody>) -> AppResult<ApiResponse<()>> {
  let op = NotifyService::user_name(&state, user.user_id).await;
  NotifyService::update_template(&state, b, &op).await?;
  Ok(ApiResponse::ok())
}

async fn delete_template(State(state): State<AppState>, Path(ids): Path<String>) -> AppResult<ApiResponse<()>> {
  NotifyService::delete_template(&state, split_ids(&ids)).await?;
  Ok(ApiResponse::ok())
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct SendBody {
  pub template_code: String,
  pub user_id: i64,
  pub params: Option<Value>,
}

async fn send_test(State(state): State<AppState>, Json(b): Json<SendBody>) -> AppResult<ApiResponse<()>> {
  NotifyService::send(&state, &b.template_code, b.user_id, b.params.as_ref()).await?;
  Ok(ApiResponse::ok())
}

// ========== 我的消息 ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct MyListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub read_status: Option<String>,
}

async fn my_list(State(state): State<AppState>, Extension(user): Extension<CurrentUser>, Query(q): Query<MyListQuery>) -> AppResult<ApiResponse<PageData<notify_message::Model>>> {
  let (rows, total) = NotifyService::my_list(&state, user.user_id, q.read_status.as_deref(), q.pagination.offset(), q.pagination.limit()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

async fn unread_count(State(state): State<AppState>, Extension(user): Extension<CurrentUser>) -> AppResult<ApiResponse<u64>> {
  Ok(ApiResponse::success(NotifyService::unread_count(&state, user.user_id).await?))
}

#[derive(Debug, Deserialize)]
pub struct ReadBody {
  pub ids: Vec<i64>,
}

async fn read(State(state): State<AppState>, Extension(user): Extension<CurrentUser>, Json(b): Json<ReadBody>) -> AppResult<ApiResponse<()>> {
  NotifyService::mark_read(&state, user.user_id, b.ids).await?;
  Ok(ApiResponse::ok())
}

async fn read_all(State(state): State<AppState>, Extension(user): Extension<CurrentUser>) -> AppResult<ApiResponse<()>> {
  NotifyService::mark_all_read(&state, user.user_id).await?;
  Ok(ApiResponse::ok())
}

async fn delete_message(State(state): State<AppState>, Extension(user): Extension<CurrentUser>, Path(ids): Path<String>) -> AppResult<ApiResponse<()>> {
  NotifyService::delete_message(&state, user.user_id, split_ids(&ids)).await?;
  Ok(ApiResponse::ok())
}

// 空 ids 路径：DELETE /system/notify/message/ (无 path param)
async fn delete_message_empty() -> AppResult<ApiResponse<()>> {
  Ok(ApiResponse::ok())
}

fn split_ids(s: &str) -> Vec<i64> {
  s.split(',').filter_map(|x| x.trim().parse().ok()).collect()
}

// 路由，对齐 NestJS NotifyController（/system/notify）
pub fn routes(state: AppState) -> Router {
  let meta = |p: &str| Extension(RouteMetadata { required_perms: Some(perm(p)), ..Default::default() });
  Router::new()
    .merge(Router::new().route("/system/notify/template/list", get(template_list)).route_layer(meta("system:notify-template:query")))
    .merge(Router::new().route("/system/notify/template/{id}", get(template_detail)).route_layer(meta("system:notify-template:query")))
    .merge(Router::new().route("/system/notify/template", post(add_template)).route_layer(meta("system:notify-template:add")))
    .merge(Router::new().route("/system/notify/template", put(update_template)).route_layer(meta("system:notify-template:edit")))
    .merge(Router::new().route("/system/notify/template/{id}", delete(delete_template)).route_layer(meta("system:notify-template:remove")))
    .merge(Router::new().route("/system/notify/send-test", post(send_test)).route_layer(meta("system:notify-template:edit")))
    // 我的消息（仅登录）
    .merge(Router::new().route("/system/notify/message/my-list", get(my_list)))
    .merge(Router::new().route("/system/notify/message/unread-count", get(unread_count)))
    .merge(Router::new().route("/system/notify/message/read", put(read)))
    .merge(Router::new().route("/system/notify/message/read-all", put(read_all)))
    .merge(Router::new().route("/system/notify/message/", delete(delete_message_empty)))
    .merge(Router::new().route("/system/notify/message/{id}", delete(delete_message)))
    .with_state(state)
}
