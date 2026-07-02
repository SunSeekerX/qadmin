use axum::extract::{ConnectInfo, State};
use axum::http::HeaderMap;
use axum::{Extension, Json};
use fred::prelude::*;
use std::net::SocketAddr;
use validator::Validate;

use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult, IntoCacheError};
use qadmin_core::redis_keys;
use qadmin_core::response::ApiResponse;
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

use crate::login_dto::{CaptchaResult, LoginBody, LoginResult, UserInfoResult};
use crate::login_log_service::{LoginLogParams, LoginLogService};
use crate::login_service::LoginService;

pub async fn login(
  State(state): State<AppState>,
  ConnectInfo(addr): ConnectInfo<SocketAddr>,
  headers: HeaderMap,
  Json(body): Json<LoginBody>,
) -> AppResult<ApiResponse<LoginResult>> {
  body
    .validate()
    .map_err(|e| AppError::BadRequest(e.to_string()))?;

  let ip = extract_client_ip(&headers, &addr);

  // 检查是否需要验证码（3 次失败后强制要求）
  let captcha_required = LoginService::check_captcha_required(&state, &ip).await.unwrap_or(false);
  let has_captcha = matches!((&body.code, &body.uuid), (Some(code), Some(uuid)) if !code.is_empty() && !uuid.is_empty());

  if captcha_required && !has_captcha {
    return Err(AppError::BadRequest("需要验证码".into()));
  }

  // 验证码校验（如有）
  if let (Some(code), Some(uuid)) = (&body.code, &body.uuid) {
    if !code.is_empty() && !uuid.is_empty() {
      let captcha_key = redis_keys::captcha(uuid);
      let stored: Option<String> = state.redis.get(&captcha_key).await.cache_err()?;
      let _: () = state.redis.del(&captcha_key).await.cache_err()?;
      match stored {
        Some(answer) if answer == *code => {}
        _ => return Err(AppError::BadRequest("验证码错误".into())),
      }
    }
  }

  let user_agent = headers
    .get("user-agent")
    .and_then(|v| v.to_str().ok())
    .unwrap_or("");

  // 先读取失败次数（供风险评分用），认证失败后再递增
  let attempts_key = redis_keys::admin_login_attempts(&ip);
  let login_attempts: i64 = state.redis.get(&attempts_key).await.unwrap_or(0);

  tracing::info!("[login] ip={ip}, attempts={login_attempts}");

  // 认证（失败时递增登录尝试计数 + 写失败日志）
  let user = match LoginService::authenticate(&state, &body.username, &body.password).await {
    Ok(user) => {
      tracing::info!("[login] 认证成功: user_id={}", user.user_id);
      user
    }
    Err(err) => {
      let _: i64 = state.redis.incr(&attempts_key).await.unwrap_or(0);
      let _: () = state.redis.expire(&attempts_key, 3600, None).await.unwrap_or(());
      // 异步写失败登录日志（不阻塞错误返回）
      let db = state.db_admin.clone();
      let username = body.username.clone();
      let ip_clone = ip.clone();
      let ua = user_agent.to_string();
      let err_msg = format!("{err}");
      tokio::spawn(async move {
        LoginLogService::record_login_log(
          &db,
          &LoginLogParams {
            username: &username,
            ip: &ip_clone,
            user_agent: &ua,
            status: "1",
            msg: &err_msg,
            login_attempts,
          },
        )
        .await;
      });
      return Err(err);
    }
  };

  let pv = LoginService::get_or_init_password_version(&state, user.user_id).await?;
  let session_id = &uuid::Uuid::new_v4().simple().to_string()[..12];
  let token = LoginService::generate_token(&state, user.user_id, pv, session_id, user.tenant_id)?;
  tracing::info!("[login] token 生成成功");

  // 写成功登录日志（GeoIP + 风险评分 + 旅行检测）
  let log_result = LoginLogService::record_login_log(
    &state.db_admin,
    &LoginLogParams {
      username: &body.username,
      ip: &ip,
      user_agent,
      status: "0",
      msg: "登录成功",
      login_attempts,
    },
  )
  .await;
  tracing::info!("[login] 登录日志写入完成");

  LoginService::cache_user_session(&state, &user, &token, session_id, &ip, user_agent, &log_result).await?;
  tracing::info!("[login] session 缓存完成");

  // 清除登录失败计数
  let _: () = state.redis.del(&attempts_key).await.unwrap_or(());

  // 更新登录信息
  use crate::entities::sys_user;
  use sea_orm::{ActiveModelTrait, EntityTrait, Set};
  let mut active: sys_user::ActiveModel = sea_orm::IntoActiveModel::into_active_model(user.clone());
  active.login_ip = Set(Some(ip));
  active.login_date = Set(Some(time_utils::now_utc()));
  let _ = active.update(&state.db_admin).await;

  Ok(ApiResponse::success(LoginResult { token }))
}

pub async fn logout(
  State(state): State<AppState>,
  headers: HeaderMap,
) -> AppResult<ApiResponse<()>> {
  // @Public: 无 token 直接 ok，有 token 解析后清除 session
  let token = headers.get("authorization")
    .and_then(|v| v.to_str().ok())
    .and_then(|s| s.strip_prefix("Bearer "));
  if let Some(token) = token {
    let key = jsonwebtoken::DecodingKey::from_secret(state.config.jwt.secret.as_bytes());
    let mut validation = jsonwebtoken::Validation::default();
    validation.validate_exp = false; // 即使过期也要清除 session
    if let Ok(data) = jsonwebtoken::decode::<qadmin_core::auth::AdminClaims>(token, &key, &validation) {
      let user_id = data.claims.user_id;
      if let Some(session_id) = &data.claims.sid {
        // 有 sid: 只删该 session 的 online key + 从 tokens set 中移除
        let online_key = redis_keys::admin_online_session(user_id, session_id);
        let _: () = state.redis.del(&online_key).await.unwrap_or(());
        let tokens_key = redis_keys::admin_tokens(user_id);
        let _: i64 = state.redis.srem(&tokens_key, token).await.unwrap_or(0);
        // 也尝试删除单 token key（单会话模式兼容）
        let token_key = redis_keys::admin_token(user_id);
        let stored: Option<String> = state.redis.get(&token_key).await.unwrap_or(None);
        if stored.as_deref() == Some(token) {
          let _: () = state.redis.del(&token_key).await.unwrap_or(());
        }
        // 兼容旧格式单键
        let _: () = state.redis.del(&redis_keys::admin_online(user_id)).await.unwrap_or(());
      } else {
        // 无 sid: 回退到全量清除
        LoginService::clear_session(&state, user_id).await?;
      }
    }
  }
  Ok(ApiResponse::ok())
}

pub async fn captcha_image(State(state): State<AppState>) -> AppResult<ApiResponse<CaptchaResult>> {
  let uuid = uuid::Uuid::new_v4().to_string();
  let (text, answer) = LoginService::generate_captcha();

  // 存 Redis
  let captcha_key = redis_keys::captcha(&uuid);
  state
    .redis
    .set::<(), _, _>(
      &captcha_key,
      &answer,
      Some(Expiration::EX(redis_keys::TTL_CAPTCHA as i64)),
      None,
      false,
    )
    .await
    .cache_err()?;

  let img = svg_captcha_image(&text);

  Ok(ApiResponse::success(CaptchaResult {
    captcha_enabled: true,
    uuid,
    img,
  }))
}

pub async fn get_info(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
) -> AppResult<ApiResponse<UserInfoResult>> {
  let (user_json, roles, permissions) = LoginService::get_user_info(&state, user.user_id).await?;
  Ok(ApiResponse::success(UserInfoResult {
    user: user_json,
    roles,
    permissions,
  }))
}

pub async fn get_routers(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
) -> AppResult<Json<serde_json::Value>> {
  let routers = LoginService::get_routers(&state, user.user_id).await?;
  Ok(Json(serde_json::json!({
      "code": 200,
      "msg": "操作成功",
      "data": routers,
  })))
}

pub async fn check_captcha_required(
  State(state): State<AppState>,
  ConnectInfo(addr): ConnectInfo<SocketAddr>,
  headers: HeaderMap,
) -> AppResult<ApiResponse<serde_json::Value>> {
  // 优先从 x-forwarded-for 取真实 IP，回退到 socket 地址
  let ip = headers
    .get("x-forwarded-for")
    .and_then(|v| v.to_str().ok())
    .map(|v| v.trim().to_string())
    .filter(|ip| !ip.is_empty())
    .unwrap_or_else(|| addr.ip().to_string());

  let required = LoginService::check_captcha_required(&state, &ip).await?;
  Ok(ApiResponse::success(
    serde_json::json!({ "captchaRequired": required }),
  ))
}

// SVG 验证码图片（带干扰线和字符变换，无需外部图形库）
fn svg_captcha_image(text: &str) -> String {
  use std::fmt::Write;
  let width = 160;
  let height = 40;
  let mut svg = format!(
    r##"<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}">"##
  );
  // 背景
  let _ = write!(svg, r##"<rect fill="#f0f0f0" width="{width}" height="{height}"/>"##);
  // 干扰线（伪随机，基于验证码文本 hash）
  let seed: u32 = text.bytes().fold(0u32, |acc, b| acc.wrapping_mul(31).wrapping_add(b as u32));
  let colors = ["#ccc", "#bbb", "#ddd", "#aaa", "#c0c0c0"];
  for i in 0..5u32 {
    let s = seed.wrapping_add(i.wrapping_mul(7919));
    let x1 = (s % (width as u32)) as i32;
    let y1 = ((s / 3) % (height as u32)) as i32;
    let x2 = ((s / 7) % (width as u32)) as i32;
    let y2 = ((s / 11) % (height as u32)) as i32;
    let color = colors[(i as usize) % colors.len()];
    let _ = write!(svg, r##"<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="{color}" stroke-width="1"/>"##);
  }
  // 字符（每个字符独立定位 + 旋转）
  let char_colors = ["#333", "#555", "#222", "#444", "#666"];
  let char_width = width as f32 / (text.len() as f32 + 1.0);
  for (i, ch) in text.chars().enumerate() {
    let s = seed.wrapping_add((i as u32).wrapping_mul(1301));
    let x = char_width * (i as f32 + 0.8);
    let y = 26.0 + ((s % 8) as f32 - 4.0);
    let rotate = ((s / 5) % 30) as i32 - 15;
    let color = char_colors[i % char_colors.len()];
    let font_size = 18 + (s % 6) as i32;
    let _ = write!(
      svg,
      r#"<text x="{x:.0}" y="{y:.0}" font-size="{font_size}" font-family="monospace" fill="{color}" transform="rotate({rotate},{x:.0},{y:.0})">{ch}</text>"#
    );
  }
  // 噪点
  for i in 0..20u32 {
    let s = seed.wrapping_add(i.wrapping_mul(3571));
    let cx = (s % (width as u32)) as i32;
    let cy = ((s / 13) % (height as u32)) as i32;
    let _ = write!(svg, r##"<circle cx="{cx}" cy="{cy}" r="1" fill="#999"/>"##);
  }
  svg.push_str("</svg>");
  svg
}

// 从请求头提取客户端 IP (x-forwarded-for > x-real-ip > socket addr)
fn extract_client_ip(headers: &HeaderMap, addr: &SocketAddr) -> String {
  if let Some(v) = headers.get("x-forwarded-for").and_then(|v| v.to_str().ok()) {
    let ip = v.trim();
    if !ip.is_empty() { return ip.to_string(); }
  }
  if let Some(v) = headers.get("x-real-ip").and_then(|v| v.to_str().ok()) {
    let ip = v.trim();
    if !ip.is_empty() { return ip.to_string(); }
  }
  addr.ip().to_string()
}
