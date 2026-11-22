pub mod entities;
pub mod service;

use axum::extract::{ConnectInfo, Path, Query, State};
use axum::http::HeaderMap;
use axum::routing::{delete, get, post, put};
use axum::{Extension, Json, Router};
use sea_orm::*;
use serde::Deserialize;
use serde_json::{json, Value};
use std::net::SocketAddr;

use qadmin_core::auth::{perm, CurrentUser, RouteMetadata};
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::pagination::PaginationParams;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;
use qadmin_mod_system::login_service::LoginService;

use entities::{social_client, social_user_bind};
use service::{is_masked_or_empty, SocialService};

fn client_ip(headers: &HeaderMap, addr: Option<&SocketAddr>) -> String {
  if let Some(xff) = headers.get("x-forwarded-for").and_then(|v| v.to_str().ok()) {
    if let Some(first) = xff.split(',').next() {
      let t = first.trim();
      if !t.is_empty() {
        return t.to_string();
      }
    }
  }
  addr.map(|a| a.ip().to_string()).unwrap_or_default()
}
// ========== 公开 ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct AuthorizeQuery {
  pub r#type: String,
  pub redirect_uri: String,
  #[serde(default)]
  pub state: String,
}

async fn authorize_url(State(state): State<AppState>, Query(q): Query<AuthorizeQuery>) -> AppResult<ApiResponse<String>> {
  let url = SocialService::build_authorize_url(&state, &q.r#type, &q.redirect_uri, &q.state).await?;
  Ok(ApiResponse::success(url))
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct LoginBody {
  pub r#type: String,
  pub code: String,
  pub redirect_uri: String,
}

async fn login(
  State(state): State<AppState>,
  headers: HeaderMap,
  ConnectInfo(addr): ConnectInfo<SocketAddr>,
  Json(body): Json<LoginBody>,
) -> AppResult<ApiResponse<Value>> {
  let user_id = SocialService::resolve_login_user(&state, &body.r#type, &body.code, &body.redirect_uri).await?;
  let Some(user_id) = user_id else {
    return Ok(ApiResponse::success(json!({ "bound": false })));
  };
  let ip = client_ip(&headers, Some(&addr));
  let ua = headers.get("user-agent").and_then(|v| v.to_str().ok()).unwrap_or("");
  let token = LoginService::issue_token_for_user(&state, user_id, &ip, ua).await?;
  Ok(ApiResponse::success(json!({ "token": token })))
}

// ========== 认证 ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct BindBody {
  pub r#type: String,
  pub code: String,
  pub redirect_uri: String,
}

async fn bind(State(state): State<AppState>, Extension(user): Extension<CurrentUser>, Json(b): Json<BindBody>) -> AppResult<ApiResponse<()>> {
  SocialService::bind(&state, user.user_id, &b.r#type, &b.code, &b.redirect_uri).await?;
  Ok(ApiResponse::ok())
}

async fn unbind(State(state): State<AppState>, Extension(user): Extension<CurrentUser>, Path(typ): Path<String>) -> AppResult<ApiResponse<()>> {
  SocialService::unbind(&state, user.user_id, &typ).await?;
  Ok(ApiResponse::ok())
}

async fn my_binds(State(state): State<AppState>, Extension(user): Extension<CurrentUser>) -> AppResult<ApiResponse<Vec<social_user_bind::Model>>> {
  Ok(ApiResponse::success(SocialService::my_binds(&state, user.user_id).await?))
}

// ========== 客户端配置 ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ClientListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub name: Option<String>,
  pub status: Option<String>,
}

async fn client_list(State(state): State<AppState>, Query(q): Query<ClientListQuery>) -> AppResult<ApiResponse<PageData<social_client::Model>>> {
  let (rows, total) = SocialService::client_list(&state, q.name.as_deref(), q.status.as_deref(), q.pagination.offset(), q.pagination.limit()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

async fn client_detail(State(state): State<AppState>, Path(id): Path<i64>) -> AppResult<ApiResponse<Option<social_client::Model>>> {
  Ok(ApiResponse::success(SocialService::find_client(&state, id).await?))
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ClientBody {
  pub id: Option<i64>,
  pub name: Option<String>,
  pub r#type: String,
  pub client_id: Option<String>,
  pub client_secret: Option<String>,
  pub authorize_url: Option<String>,
  pub token_url: Option<String>,
  pub user_info_url: Option<String>,
  pub scope: Option<String>,
  pub openid_field: Option<String>,
  pub nickname_field: Option<String>,
  pub avatar_field: Option<String>,
  pub status: Option<String>,
}

async fn add_client(State(state): State<AppState>, Json(b): Json<ClientBody>) -> AppResult<ApiResponse<()>> {
  let now = time_utils::now_utc();
  let model = social_client::ActiveModel {
    name: Set(b.name.unwrap_or_default()),
    r#type: Set(b.r#type),
    client_id: Set(b.client_id.unwrap_or_default()),
    client_secret: Set(b.client_secret.unwrap_or_default()),
    authorize_url: Set(b.authorize_url.unwrap_or_default()),
    token_url: Set(b.token_url.unwrap_or_default()),
    user_info_url: Set(b.user_info_url.unwrap_or_default()),
    scope: Set(b.scope.unwrap_or_default()),
    openid_field: Set(b.openid_field.unwrap_or_else(|| "id".into())),
    nickname_field: Set(b.nickname_field.unwrap_or_else(|| "name".into())),
    avatar_field: Set(b.avatar_field.unwrap_or_else(|| "avatar_url".into())),
    status: Set(b.status.unwrap_or_else(|| "0".into())),
    create_time: Set(now),
    update_time: Set(now),
    create_by: Set(String::new()),
    update_by: Set(String::new()),
    remark: Set(Some(String::new())),
    ..Default::default()
  };
  social_client::Entity::insert(model).exec(&state.db_admin).await.map_err(|e| AppError::Database(e.to_string()))?;
  Ok(ApiResponse::ok_created())
}

async fn update_client(State(state): State<AppState>, Json(b): Json<ClientBody>) -> AppResult<ApiResponse<()>> {
  let id = b.id.ok_or_else(|| AppError::BadRequest("id 必填".into()))?;
  let exist = SocialService::find_client(&state, id).await?.ok_or_else(|| AppError::BadRequest("客户端配置不存在".into()))?;
  // 出参打码：clientSecret 留空/回传打码值时保持原值
  let secret = match &b.client_secret {
    Some(s) if !is_masked_or_empty(s) => s.clone(),
    _ => exist.client_secret.clone(),
  };
  let mut active: social_client::ActiveModel = exist.into();
  if let Some(v) = b.name { active.name = Set(v); }
  active.r#type = Set(b.r#type);
  if let Some(v) = b.client_id { active.client_id = Set(v); }
  active.client_secret = Set(secret);
  if let Some(v) = b.authorize_url { active.authorize_url = Set(v); }
  if let Some(v) = b.token_url { active.token_url = Set(v); }
  if let Some(v) = b.user_info_url { active.user_info_url = Set(v); }
  if let Some(v) = b.scope { active.scope = Set(v); }
  if let Some(v) = b.openid_field { active.openid_field = Set(v); }
  if let Some(v) = b.nickname_field { active.nickname_field = Set(v); }
  if let Some(v) = b.avatar_field { active.avatar_field = Set(v); }
  if let Some(v) = b.status { active.status = Set(v); }
  active.update_time = Set(time_utils::now_utc());
  active.update(&state.db_admin).await.map_err(|e| AppError::Database(e.to_string()))?;
  Ok(ApiResponse::ok())
}

async fn delete_client(State(state): State<AppState>, Path(ids): Path<String>) -> AppResult<ApiResponse<()>> {
  let id_list: Vec<i64> = ids.split(',').filter_map(|s| s.trim().parse().ok()).collect();
  SocialService::delete_client(&state, id_list).await?;
  Ok(ApiResponse::ok())
}

// 公开路由（authorize-url / login）
pub fn public_routes(state: AppState) -> Router {
  Router::new()
    .route("/system/social/authorize-url", get(authorize_url))
    .route("/system/social/login", post(login))
    .with_state(state)
}

// 认证路由（绑定 + 客户端配置）
pub fn routes(state: AppState) -> Router {
  let meta = |p: &str| Extension(RouteMetadata { required_perms: Some(perm(p)), ..Default::default() });
  Router::new()
    .merge(Router::new().route("/system/social/bind", post(bind)))
    .merge(Router::new().route("/system/social/unbind/{type}", delete(unbind)))
    .merge(Router::new().route("/system/social/my-binds", get(my_binds)))
    .merge(Router::new().route("/system/social/client/list", get(client_list)).route_layer(meta("system:social-client:query")))
    .merge(Router::new().route("/system/social/client/{id}", get(client_detail)).route_layer(meta("system:social-client:query")))
    .merge(Router::new().route("/system/social/client", post(add_client)).route_layer(meta("system:social-client:add")))
    .merge(Router::new().route("/system/social/client", put(update_client)).route_layer(meta("system:social-client:edit")))
    .merge(Router::new().route("/system/social/client/{id}", delete(delete_client)).route_layer(meta("system:social-client:remove")))
    .with_state(state)
}
