// API 日志模块，对齐 NestJS infra/api_log。两表全局共享
pub mod entities {
  use sea_orm::entity::prelude::*;
  use serde::{Deserialize, Serialize};

  pub mod api_access_log {
    use super::*;

    #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
    #[sea_orm(table_name = "api_access_log")]
    #[serde(rename_all = "camelCase")]
    pub struct Model {
      #[sea_orm(primary_key)]
      pub id: i64,
      pub user_id: i32,
      #[sea_orm(column_type = "String(StringLen::N(16))")]
      pub request_method: String,
      #[sea_orm(column_type = "String(StringLen::N(255))")]
      pub request_url: String,
      #[sea_orm(column_type = "Text", nullable)]
      pub request_params: Option<String>,
      #[sea_orm(column_type = "String(StringLen::N(50))")]
      pub user_ip: String,
      #[sea_orm(column_type = "String(StringLen::N(512))")]
      pub user_agent: String,
      pub status: i32,
      pub result_code: i32,
      #[sea_orm(column_type = "String(StringLen::N(512))")]
      pub result_msg: String,
      pub duration: i32,
      pub create_time: DateTime,
    }

    #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
    pub enum Relation {}
    impl ActiveModelBehavior for ActiveModel {}
  }

  pub mod api_error_log {
    use super::*;

    #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
    #[sea_orm(table_name = "api_error_log")]
    #[serde(rename_all = "camelCase")]
    pub struct Model {
      #[sea_orm(primary_key)]
      pub id: i64,
      pub user_id: i32,
      #[sea_orm(column_type = "String(StringLen::N(16))")]
      pub request_method: String,
      #[sea_orm(column_type = "String(StringLen::N(255))")]
      pub request_url: String,
      #[sea_orm(column_type = "Text", nullable)]
      pub request_params: Option<String>,
      #[sea_orm(column_type = "String(StringLen::N(50))")]
      pub user_ip: String,
      #[sea_orm(column_type = "String(StringLen::N(512))")]
      pub user_agent: String,
      #[sea_orm(column_type = "String(StringLen::N(255))")]
      pub exception_name: String,
      #[sea_orm(column_type = "Text", nullable)]
      pub exception_message: Option<String>,
      #[sea_orm(column_type = "Text", nullable)]
      pub exception_stack_trace: Option<String>,
      #[sea_orm(column_type = "Char(Some(1))")]
      pub process_status: String,
      pub create_time: DateTime,
    }

    #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
    pub enum Relation {}
    impl ActiveModelBehavior for ActiveModel {}
  }
}

pub mod middleware;
pub mod cleanup;

use axum::extract::{Path, Query, State};
use axum::routing::{delete, get, put};
use axum::{Extension, Router};
use sea_orm::*;
use serde::Deserialize;

use qadmin_core::auth::{perm, RouteMetadata};
use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::pagination::PaginationParams;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;

use entities::{api_access_log, api_error_log};

pub struct ApiLogService;

impl ApiLogService {
  pub async fn access_list(
    state: &AppState,
    request_url: Option<&str>,
    user_id: Option<i32>,
    begin_time: Option<&str>,
    end_time: Option<&str>,
    offset: u64,
    limit: u64,
  ) -> AppResult<(Vec<api_access_log::Model>, u64)> {
    let mut q = api_access_log::Entity::find();
    if let Some(u) = request_url.filter(|s| !s.is_empty()) {
      q = q.filter(api_access_log::Column::RequestUrl.contains(u));
    }
    if let Some(uid) = user_id.filter(|v| *v > 0) {
      q = q.filter(api_access_log::Column::UserId.eq(uid));
    }
    if let (Some(b), Some(e)) = (begin_time.filter(|s| !s.is_empty()), end_time.filter(|s| !s.is_empty())) {
      if let (Ok(bt), Ok(et)) = (parse_dt(b), parse_dt(e)) {
        q = q
          .filter(api_access_log::Column::CreateTime.gte(bt))
          .filter(api_access_log::Column::CreateTime.lt(et + chrono::Duration::days(1)));
      }
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q.order_by_desc(api_access_log::Column::Id).offset(Some(offset)).limit(Some(limit)).all(&state.db_admin).await.db_err()?;
    Ok((rows, total))
  }

  pub async fn error_list(
    state: &AppState,
    request_url: Option<&str>,
    process_status: Option<&str>,
    offset: u64,
    limit: u64,
  ) -> AppResult<(Vec<api_error_log::Model>, u64)> {
    let mut q = api_error_log::Entity::find();
    if let Some(u) = request_url.filter(|s| !s.is_empty()) {
      q = q.filter(api_error_log::Column::RequestUrl.contains(u));
    }
    if let Some(p) = process_status.filter(|s| !s.is_empty()) {
      q = q.filter(api_error_log::Column::ProcessStatus.eq(p));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q.order_by_desc(api_error_log::Column::Id).offset(Some(offset)).limit(Some(limit)).all(&state.db_admin).await.db_err()?;
    Ok((rows, total))
  }

  pub async fn update_error_process(state: &AppState, id: i64, process_status: String) -> AppResult<()> {
    let exist = api_error_log::Entity::find_by_id(id).one(&state.db_admin).await.db_err()?
      .ok_or_else(|| AppError::BadRequest("错误日志不存在".into()))?;
    let mut active: api_error_log::ActiveModel = exist.into();
    active.process_status = Set(process_status);
    active.update(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn clean_access(state: &AppState) -> AppResult<()> {
    api_access_log::Entity::delete_many().exec(&state.db_admin).await.db_err()?;
    Ok(())
  }
}

fn parse_dt(s: &str) -> Result<chrono::NaiveDateTime, chrono::ParseError> {
  chrono::NaiveDateTime::parse_from_str(s, "%Y-%m-%d %H:%M:%S")
}

// ========== handlers ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct AccessListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub request_url: Option<String>,
  pub user_id: Option<i32>,
  pub begin_time: Option<String>,
  pub end_time: Option<String>,
}

async fn access_list(State(state): State<AppState>, Query(q): Query<AccessListQuery>) -> AppResult<ApiResponse<PageData<api_access_log::Model>>> {
  let (rows, total) = ApiLogService::access_list(&state, q.request_url.as_deref(), q.user_id, q.begin_time.as_deref(), q.end_time.as_deref(), q.pagination.offset(), q.pagination.limit()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ErrorListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub request_url: Option<String>,
  pub process_status: Option<String>,
}

async fn error_list(State(state): State<AppState>, Query(q): Query<ErrorListQuery>) -> AppResult<ApiResponse<PageData<api_error_log::Model>>> {
  let (rows, total) = ApiLogService::error_list(&state, q.request_url.as_deref(), q.process_status.as_deref(), q.pagination.offset(), q.pagination.limit()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

#[derive(Debug, Deserialize)]
pub struct ProcessQuery {
  pub status: String,
}

async fn process(State(state): State<AppState>, Path(id): Path<i64>, Query(q): Query<ProcessQuery>) -> AppResult<ApiResponse<()>> {
  ApiLogService::update_error_process(&state, id, q.status).await?;
  Ok(ApiResponse::ok())
}

async fn clean_access(State(state): State<AppState>) -> AppResult<ApiResponse<()>> {
  ApiLogService::clean_access(&state).await?;
  Ok(ApiResponse::ok())
}

// 路由，对齐 NestJS ApiLogController（/infra/api-log）
pub fn routes(state: AppState) -> Router {
  let meta = |p: &str| Extension(RouteMetadata { required_perms: Some(perm(p)), ..Default::default() });
  Router::new()
    .merge(Router::new().route("/infra/api-log/access/list", get(access_list)).route_layer(meta("infra:api-access-log:query")))
    .merge(Router::new().route("/infra/api-log/error/list", get(error_list)).route_layer(meta("infra:api-error-log:query")))
    .merge(Router::new().route("/infra/api-log/error/{id}/process", put(process)).route_layer(meta("infra:api-error-log:edit")))
    .merge(Router::new().route("/infra/api-log/access/clean", delete(clean_access)).route_layer(meta("infra:api-access-log:remove")))
    .with_state(state)
}
