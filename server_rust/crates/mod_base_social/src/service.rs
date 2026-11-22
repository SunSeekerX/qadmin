use std::collections::HashMap;

use sea_orm::*;
use serde_json::Value;

use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

use crate::entities::{social_client, social_user, social_user_bind};

pub struct SocialService;

impl SocialService {
  async fn get_client(state: &AppState, typ: &str) -> AppResult<social_client::Model> {
    social_client::Entity::find()
      .filter(social_client::Column::Type.eq(typ))
      .filter(social_client::Column::Status.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest(format!("社交平台[{typ}]未配置或已停用")))
  }

  // 构建授权跳转地址
  pub async fn build_authorize_url(state: &AppState, typ: &str, redirect_uri: &str, oauth_state: &str) -> AppResult<String> {
    let c = Self::get_client(state, typ).await?;
    let query = [
      ("client_id", c.client_id.as_str()),
      ("redirect_uri", redirect_uri),
      ("response_type", "code"),
      ("scope", c.scope.as_str()),
      ("state", oauth_state),
    ]
    .iter()
    .map(|(k, v)| format!("{}={}", k, urlencode(v)))
    .collect::<Vec<_>>()
    .join("&");
    Ok(format!("{}?{}", c.authorize_url, query))
  }

  // 授权码换 token 再取用户信息，upsert 社交用户
  pub async fn exchange_user(state: &AppState, typ: &str, code: &str, redirect_uri: &str) -> AppResult<social_user::Model> {
    let c = Self::get_client(state, typ).await?;
    let http = reqwest::Client::builder()
      .timeout(std::time::Duration::from_secs(10))
      .build()
      .map_err(|e| AppError::Internal(e.to_string()))?;

    // 1. 换 token
    let token_params = [
      ("client_id", c.client_id.as_str()),
      ("client_secret", c.client_secret.as_str()),
      ("code", code),
      ("grant_type", "authorization_code"),
      ("redirect_uri", redirect_uri),
    ];
    let token_req = http
      .post(&c.token_url)
      .header("Accept", "application/json")
      .form(&token_params)
      .build()
      .map_err(|e| AppError::BadRequest(format!("OAuth2 token 请求构建失败: {e}")))?;
    let token_resp: HashMap<String, Value> =
      qadmin_infra::http_client::logged_send(&http, token_req, "OAuth2-token")
        .await
        .map_err(|e| AppError::BadRequest(format!("OAuth2 token 请求失败: {e}")))?
        .json()
        .await
        .unwrap_or_default();
    let access_token = token_resp.get("access_token").and_then(|v| v.as_str()).unwrap_or("");
    if access_token.is_empty() {
      return Err(AppError::BadRequest("获取访问令牌失败".into()));
    }

    // 2. 取用户信息
    let user_req = http
      .get(&c.user_info_url)
      .header("Authorization", format!("Bearer {access_token}"))
      .header("Accept", "application/json")
      .build()
      .map_err(|e| AppError::BadRequest(format!("OAuth2 用户信息请求构建失败: {e}")))?;
    let user_info: HashMap<String, Value> =
      qadmin_infra::http_client::logged_send(&http, user_req, "OAuth2-userinfo")
        .await
        .map_err(|e| AppError::BadRequest(format!("OAuth2 用户信息请求失败: {e}")))?
        .json()
        .await
        .unwrap_or_default();
    let openid = field_str(&user_info, &c.openid_field);
    if openid.is_empty() {
      return Err(AppError::BadRequest("获取社交用户标识失败".into()));
    }
    let nickname = field_str(&user_info, &c.nickname_field);
    let avatar = field_str(&user_info, &c.avatar_field);
    let raw = serde_json::to_string(&user_info).unwrap_or_default();

    // 3. upsert
    let now = time_utils::now_utc();
    let exist = social_user::Entity::find()
      .filter(social_user::Column::ClientType.eq(typ))
      .filter(social_user::Column::Openid.eq(&openid))
      .one(&state.db_admin)
      .await
      .db_err()?;
    if let Some(mut s) = exist {
      let id = s.id;
      let mut active: social_user::ActiveModel = s.clone().into();
      active.nickname = Set(nickname.clone());
      active.avatar = Set(avatar.clone());
      active.raw_info = Set(Some(raw));
      active.update_time = Set(now);
      active.update(&state.db_admin).await.db_err()?;
      s.id = id;
      s.nickname = nickname;
      s.avatar = avatar;
      return Ok(s);
    }
    let model = social_user::ActiveModel {
      client_type: Set(typ.to_string()),
      openid: Set(openid),
      nickname: Set(nickname),
      avatar: Set(avatar),
      raw_info: Set(Some(raw)),
      create_time: Set(now),
      update_time: Set(now),
      create_by: Set(String::new()),
      update_by: Set(String::new()),
      remark: Set(Some(String::new())),
      ..Default::default()
    };
    let res = social_user::Entity::insert(model).exec(&state.db_admin).await.db_err()?;
    social_user::Entity::find_by_id(res.last_insert_id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::Internal("社交用户写入后读取失败".into()))
  }

  // 社交登录：解析绑定的后台用户编号，未绑定返回 None
  pub async fn resolve_login_user(state: &AppState, typ: &str, code: &str, redirect_uri: &str) -> AppResult<Option<i64>> {
    let social = Self::exchange_user(state, typ, code, redirect_uri).await?;
    let bind = social_user_bind::Entity::find()
      .filter(social_user_bind::Column::ClientType.eq(typ))
      .filter(social_user_bind::Column::SocialUserId.eq(social.id as i32))
      .one(&state.db_admin)
      .await
      .db_err()?;
    Ok(bind.map(|b| b.user_id as i64))
  }

  pub async fn bind(state: &AppState, user_id: i64, typ: &str, code: &str, redirect_uri: &str) -> AppResult<()> {
    let social = Self::exchange_user(state, typ, code, redirect_uri).await?;
    let exist = social_user_bind::Entity::find()
      .filter(social_user_bind::Column::ClientType.eq(typ))
      .filter(social_user_bind::Column::SocialUserId.eq(social.id as i32))
      .one(&state.db_admin)
      .await
      .db_err()?;
    if let Some(b) = exist {
      if b.user_id as i64 != user_id {
        return Err(AppError::BadRequest("该社交账号已绑定其他用户".into()));
      }
      return Ok(());
    }
    let now = time_utils::now_utc();
    let model = social_user_bind::ActiveModel {
      user_id: Set(user_id as i32),
      client_type: Set(typ.to_string()),
      social_user_id: Set(social.id as i32),
      create_time: Set(now),
      update_time: Set(now),
      create_by: Set(String::new()),
      update_by: Set(String::new()),
      remark: Set(Some(String::new())),
      ..Default::default()
    };
    social_user_bind::Entity::insert(model).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn unbind(state: &AppState, user_id: i64, typ: &str) -> AppResult<()> {
    social_user_bind::Entity::delete_many()
      .filter(social_user_bind::Column::UserId.eq(user_id as i32))
      .filter(social_user_bind::Column::ClientType.eq(typ))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  pub async fn my_binds(state: &AppState, user_id: i64) -> AppResult<Vec<social_user_bind::Model>> {
    social_user_bind::Entity::find()
      .filter(social_user_bind::Column::UserId.eq(user_id as i32))
      .all(&state.db_admin)
      .await
      .db_err()
  }

  // ========== 客户端配置 ==========

  pub async fn client_list(state: &AppState, name: Option<&str>, status: Option<&str>, offset: u64, limit: u64) -> AppResult<(Vec<social_client::Model>, u64)> {
    let mut q = social_client::Entity::find();
    if let Some(n) = name.filter(|s| !s.is_empty()) {
      q = q.filter(social_client::Column::Name.contains(n));
    }
    if let Some(s) = status.filter(|s| !s.is_empty()) {
      q = q.filter(social_client::Column::Status.eq(s));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q.order_by_asc(social_client::Column::CreateTime).offset(Some(offset)).limit(Some(limit)).all(&state.db_admin).await.db_err()?;
    Ok((rows, total))
  }

  pub async fn find_client(state: &AppState, id: i64) -> AppResult<Option<social_client::Model>> {
    social_client::Entity::find_by_id(id).one(&state.db_admin).await.db_err()
  }

  pub async fn delete_client(state: &AppState, ids: Vec<i64>) -> AppResult<()> {
    social_client::Entity::delete_many().filter(social_client::Column::Id.is_in(ids)).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }
}

fn field_str(m: &HashMap<String, Value>, key: &str) -> String {
  match m.get(key) {
    Some(Value::String(s)) => s.clone(),
    Some(v) => v.to_string().trim_matches('"').to_string(),
    None => String::new(),
  }
}

// 掩码占位或空（编辑时不覆盖真实密钥）
pub fn is_masked_or_empty(s: &str) -> bool {
  s.is_empty() || s.chars().all(|c| c == '*')
}

// 简单 URL 编码（query 参数值），仅转义非字母数字与少量安全字符
fn urlencode(s: &str) -> String {
  let mut out = String::with_capacity(s.len());
  for b in s.bytes() {
    match b {
      b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'-' | b'_' | b'.' | b'~' => out.push(b as char),
      _ => out.push_str(&format!("%{:02X}", b)),
    }
  }
  out
}
