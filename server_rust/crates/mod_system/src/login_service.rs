use fred::prelude::*;
use sea_orm::{ColumnTrait, EntityTrait, QueryFilter};
use tokio_stream::StreamExt;

use crate::entities::{sys_dept, sys_menu, sys_user};
use qadmin_middleware::auth_cache::load_admin_permission_cache;
use qadmin_core::auth::AdminClaims;
use qadmin_core::crypto::check_bcrypt;
use qadmin_core::error::{AppError, AppResult, IntoCacheError, IntoDatabaseError};
use qadmin_core::redis_keys;
use qadmin_infra::app_state::AppState;

use crate::login_dto::{RouterMetaVo, RouterVo};
use crate::login_log_service::LoginLogResult;

pub struct LoginService;

impl LoginService {
  pub async fn get_or_init_password_version(state: &AppState, user_id: i64) -> AppResult<i32> {
    let version_key = redis_keys::admin_version(user_id);
    let current: Option<String> = state.redis.get(&version_key).await.cache_err()?;
    if let Some(current_version) = current.and_then(|value| value.parse::<i32>().ok()) {
      return Ok(current_version);
    }
    let _: bool = state
      .redis
      .set::<bool, _, _>(
        &version_key,
        "1",
        None,
        Some(fred::types::SetOptions::NX),
        false,
      )
      .await
      .cache_err()?;
    let initialized: Option<String> = state.redis.get(&version_key).await.cache_err()?;
    Ok(
      initialized
        .and_then(|value| value.parse::<i32>().ok())
        .unwrap_or(1),
    )
  }

  pub async fn authenticate(
    state: &AppState,
    username: &str,
    password: &str,
  ) -> AppResult<sys_user::Model> {
    let user = sys_user::Entity::find()
      .filter(sys_user::Column::UserName.eq(username))
      .filter(sys_user::Column::DelFlag.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest("用户不存在或密码错误".into()))?;

    if user.status == "1" {
      return Err(AppError::BadRequest("用户已停用".into()));
    }

    if !check_bcrypt(password, &user.password) {
      return Err(AppError::BadRequest("用户不存在或密码错误".into()));
    }

    Ok(user)
  }

  // 生成 JWT token
  pub fn generate_token(state: &AppState, user_id: i64, pv: i32, session_id: &str, tenant_id: i32) -> AppResult<String> {
    let exp = jsonwebtoken::get_current_timestamp() + state.config.jwt.token_period;
    let claims = AdminClaims {
      user_id,
      pv,
      exp,
      sid: Some(session_id.to_string()),
      tenant_id,
    };
    let key = jsonwebtoken::EncodingKey::from_secret(state.config.jwt.secret.as_bytes());
    jsonwebtoken::encode(&jsonwebtoken::Header::default(), &claims, &key)
      .map_err(|e| AppError::Internal(format!("JWT 编码失败: {e}")))
  }

  // 社交登录：为已知用户编号签发 token（不校验密码，对齐 NestJS issueTokenForSocial）
  pub async fn issue_token_for_user(state: &AppState, user_id: i64, ip: &str, user_agent: &str) -> AppResult<String> {
    let user = sys_user::Entity::find_by_id(user_id)
      .filter(sys_user::Column::DelFlag.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest("用户不存在".into()))?;
    if user.status == "1" {
      return Err(AppError::BadRequest("账号已被停用".into()));
    }
    // 校验用户真实归属租户合法（存在/未停用/未过期），对齐 NestJS issueTokenForSocial 的 validTenant。
    // 拦截被绑定到失效租户的用户继续通过社交登录拿到后台 token。
    if qadmin_mod_base_tenant::tenant_context::is_enabled() {
      qadmin_mod_base_tenant::tenant_service::TenantService::valid_tenant(state, user.tenant_id).await?;
    }
    let pv = Self::get_or_init_password_version(state, user_id).await?;
    let session_id = &uuid::Uuid::new_v4().simple().to_string()[..12];
    let token = Self::generate_token(state, user_id, pv, session_id, user.tenant_id)?;
    // 写成功登录日志（对齐 NestJS issueTokenForSocial 复用 issueToken 的副作用）
    let log_result = crate::login_log_service::LoginLogService::record_login_log(
      &state.db_admin,
      &crate::login_log_service::LoginLogParams {
        username: &user.user_name,
        ip,
        user_agent,
        status: "0",
        msg: "社交登录成功",
        login_attempts: 0,
      },
    )
    .await;
    Self::cache_user_session(state, &user, &token, session_id, ip, user_agent, &log_result).await?;
    // 清除同 IP 登录失败计数（对齐 NestJS issueToken → resetLoginAttempts）
    let _: () = state.redis.del(&redis_keys::admin_login_attempts(ip)).await.unwrap_or(());
    // 更新最后登录信息（login_ip / login_date）
    {
      use sea_orm::{ActiveModelTrait, IntoActiveModel, Set};
      let mut active: sys_user::ActiveModel = user.clone().into_active_model();
      active.login_ip = Set(Some(ip.to_string()));
      active.login_date = Set(Some(qadmin_core::time_utils::now_utc()));
      let _ = active.update(&state.db_admin).await;
    }
    Ok(token)
  }

  // 缓存用户会话信息到 Redis
  pub async fn cache_user_session(
    state: &AppState,
    user: &sys_user::Model,
    token: &str,
    session_id: &str,
    ip: &str,
    user_agent: &str,
    log_result: &LoginLogResult,
  ) -> AppResult<()> {
    let user_id = user.user_id;
    let ttl = state.config.jwt.token_period;
    let expiration = Some(Expiration::EX(ttl as i64));

    if user.allow_multi_session == Some(1) {
      // 多会话模式：用 Set 存储多个 token
      let tokens_key = redis_keys::admin_tokens(user_id);
      state.redis.sadd::<(), _, _>(&tokens_key, token).await.cache_err()?;
      state.redis.expire::<(), _>(&tokens_key, ttl as i64, None).await.cache_err()?;
    } else {
      // 单会话模式：清旧 online session + 覆盖旧 token
      Self::clear_user_online_sessions(state, user_id).await;
      let token_key = redis_keys::admin_token(user_id);
      state
        .redis
        .set::<(), _, _>(&token_key, token, expiration.clone(), None, false)
        .await
        .cache_err()?;
    }

    // 存密码版本
    let pv_key = redis_keys::admin_version(user_id);
    let pv = Self::get_or_init_password_version(state, user_id).await?;
    state
      .redis
      .set::<(), _, _>(&pv_key, pv, None, None, false)
      .await
      .cache_err()?;

    // 存用户名
    let name_key = redis_keys::admin_name(user_id);
    state
      .redis
      .set::<(), _, _>(&name_key, &user.user_name, expiration.clone(), None, false)
      .await
      .cache_err()?;

    // 存昵称
    let nick_key = redis_keys::admin_nick_name(user_id);
    state
      .redis
      .set::<(), _, _>(&nick_key, &user.nick_name, expiration.clone(), None, false)
      .await
      .cache_err()?;

    // 查询并缓存部门信息
    let mut dept_name = String::new();
    if let Some(dept_id) = user.dept_id {
      let dept = sys_dept::Entity::find_by_id(dept_id as i64)
        .one(&state.db_admin)
        .await
        .db_err()?;
      if let Some(dept) = dept {
        dept_name = dept.dept_name.clone();
      }
      let dept_id_key = redis_keys::admin_dept_id(user_id);
      state
        .redis
        .set::<(), _, _>(&dept_id_key, dept_id, expiration.clone(), None, false)
        .await
        .cache_err()?;
      let dept_name_key = redis_keys::admin_dept_name(user_id);
      state
        .redis
        .set::<(), _, _>(&dept_name_key, &dept_name, expiration.clone(), None, false)
        .await
        .cache_err()?;
    }

    load_admin_permission_cache(state, user_id).await?;

    // 写在线 session
    let (browser, os) = parse_user_agent(user_agent);
    let online_key = redis_keys::admin_online_session(user_id, session_id);
    let login_time = qadmin_core::time_utils::format_biz_time(&qadmin_core::time_utils::now_utc());
    let online_data = serde_json::json!({
      "userName": user.user_name,
      "ipaddr": ip,
      "browser": browser,
      "os": os,
      "status": "0",
      "msg": "登录成功",
      "loginTime": login_time,
      "tokenId": online_key,
      "deptName": dept_name,
      "sessionId": session_id,
      "jwtToken": token,
      "riskScore": log_result.risk_score,
      "riskDetail": log_result.risk_detail,
    });
    state
      .redis
      .set::<(), _, _>(
        &online_key,
        online_data.to_string(),
        expiration,
        None,
        false,
      )
      .await
      .cache_err()?;

    Ok(())
  }

  // 缓存用户权限和角色
  pub async fn cache_permissions(state: &AppState, user_id: i64) -> AppResult<()> {
    load_admin_permission_cache(state, user_id).await?;
    Ok(())
  }

  // 获取用户信息（从 Redis + DB）
  pub async fn get_user_info(
    state: &AppState,
    user_id: i64,
  ) -> AppResult<(serde_json::Value, Vec<String>, Vec<String>)> {
    let user = sys_user::Entity::find_by_id(user_id)
      .filter(sys_user::Column::DelFlag.eq("0"))
      .filter(sys_user::Column::Status.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::Unauthorized("用户信息已被修改".into()))?;

    let cache = load_admin_permission_cache(state, user_id).await?;

    let user_json = serde_json::to_value(&user).unwrap_or_default();
    Ok((user_json, cache.role_keys, cache.permissions))
  }

  // 获取用户路由菜单树
  pub async fn get_routers(state: &AppState, user_id: i64) -> AppResult<Vec<RouterVo>> {
    // 判断是否管理员
    let cache = load_admin_permission_cache(state, user_id).await?;
    let is_admin = cache.role_keys.iter().any(|role_key| role_key == "admin");

    // 查菜单
    let menus = if is_admin {
      sys_menu::Entity::find()
        .filter(sys_menu::Column::Status.eq("0"))
        .filter(sys_menu::Column::MenuType.is_in(["M", "C"]))
        .all(&state.db_admin)
        .await
        .db_err()?
    } else {
      let menu_ids = load_user_enabled_role_menu_ids(state, user_id).await?;

      if menu_ids.is_empty() {
        return Ok(vec![]);
      }

      sys_menu::Entity::find()
        .filter(sys_menu::Column::MenuId.is_in(menu_ids))
        .filter(sys_menu::Column::Status.eq("0"))
        .filter(sys_menu::Column::MenuType.is_in(["M", "C"]))
        .all(&state.db_admin)
        .await
        .db_err()?
    };

    Ok(Self::build_menu_tree(filter_disabled_menu_tree(menus), 0))
  }

  // 递归构建菜单树
  fn build_menu_tree(menus: Vec<sys_menu::Model>, parent_id: i64) -> Vec<RouterVo> {
    let mut result = Vec::new();
    let children: Vec<&sys_menu::Model> = menus
      .iter()
      .filter(|m| m.parent_id.unwrap_or(0) == parent_id)
      .collect();

    for menu in children {
      let is_dir = menu.menu_type == "M";
      let is_menu = menu.menu_type == "C";
      let is_frame = menu.is_frame;
      let is_cache = menu.is_cache.parse::<i32>().unwrap_or(0);
      let path_str = menu.path.clone().unwrap_or_default();

      let mut router = RouterVo {
        name: Self::capitalize(&path_str),
        path: if parent_id == 0 {
          format!("/{path_str}")
        } else {
          path_str.clone()
        },
        component: if is_dir {
          if parent_id == 0 {
            Some("Layout".to_string())
          } else {
            Some("ParentView".to_string())
          }
        } else if is_menu {
          menu.component.clone()
        } else {
          None
        },
        query: menu.query.clone(),
        hidden: menu.visible == "1",
        redirect: if is_dir {
          Some("noRedirect".to_string())
        } else {
          None
        },
        always_show: is_dir,
        meta: RouterMetaVo {
          title: menu.menu_name.clone(),
          icon: menu.icon.clone().unwrap_or_default(),
          no_cache: is_cache == 1,
          link: if is_frame == 0 {
            menu.component.clone()
          } else {
            None
          },
        },
        children: Self::build_menu_tree(menus.clone(), menu.menu_id),
      };

      // 单个 C 菜单在顶级目录时需要包一层 Layout
      if parent_id == 0 && is_menu {
        let inner = RouterVo {
          name: Self::capitalize(&path_str),
          path: path_str.clone(),
          component: menu.component.clone(),
          query: menu.query.clone(),
          hidden: false,
          redirect: None,
          always_show: false,
          meta: router.meta.clone(),
          children: vec![],
        };
        router.name = String::new();
        router.path = format!("/{path_str}");
        router.component = Some("Layout".to_string());
        router.meta = RouterMetaVo {
          title: menu.menu_name.clone(),
          icon: menu.icon.clone().unwrap_or_default(),
          no_cache: false,
          link: None,
        };
        router.children = vec![inner];
      }

      result.push(router);
    }

    result
  }

  fn capitalize(s: &str) -> String {
    let mut chars = s.chars();
    match chars.next() {
      None => String::new(),
      Some(c) => c.to_uppercase().to_string() + chars.as_str(),
    }
  }

  // 检查是否需要验证码（3 次失败登录后要求验证码）
  pub async fn check_captcha_required(state: &AppState, ip: &str) -> AppResult<bool> {
    let key = redis_keys::admin_login_attempts(ip);
    let count: i64 = state.redis.get(&key).await.unwrap_or(0);
    Ok(count >= 3)
  }

  // 清除用户会话
  pub async fn clear_session(state: &AppState, user_id: i64) -> AppResult<()> {
    let keys = [
      redis_keys::admin_token(user_id),
      redis_keys::admin_tokens(user_id),
      redis_keys::admin_version(user_id),
      redis_keys::admin_name(user_id),
      redis_keys::admin_nick_name(user_id),
      redis_keys::admin_permissions(user_id),
      redis_keys::admin_role_keys(user_id),
      redis_keys::admin_roles(user_id),
      redis_keys::admin_dept_id(user_id),
      redis_keys::admin_dept_name(user_id),
    ];
    for key in &keys {
      let _: () = state.redis.del(key).await.cache_err()?;
    }
    // 清理所有 online session key
    Self::clear_user_online_sessions(state, user_id).await;
    Ok(())
  }

  // 清除用户所有 online session key（兼容旧单键 + 新 session 粒度）
  pub async fn clear_user_online_sessions(state: &AppState, user_id: i64) {
    // 兼容旧格式：先删单键
    let _ = state.redis.del::<(), _>(&redis_keys::admin_online(user_id)).await;
    // SCAN 删 session 粒度 key
    let pattern = redis_keys::admin_online_scan_pattern(user_id);
    let mut stream = state.redis.next().scan_buffered(&pattern, Some(100), None);
    let mut keys_to_delete: Vec<String> = Vec::new();
    while let Some(result) = stream.next().await {
      if let Ok(key) = result {
        let key_str: String = key.as_str_lossy().to_string();
        keys_to_delete.push(key_str);
      }
    }
    for key in &keys_to_delete {
      let _ = state.redis.del::<(), _>(key).await;
    }
  }

  // 生成简易验证码（数字运算）
  pub fn generate_captcha() -> (String, String) {
    use rand::Rng;
    let mut rng = rand::rng();
    let a: u32 = rng.random_range(1..=20);
    let b: u32 = rng.random_range(1..=20);
    let text = format!("{a} + {b} = ?");
    let answer = (a + b).to_string();
    (text, answer)
  }
}

async fn load_user_enabled_role_menu_ids(state: &AppState, user_id: i64) -> AppResult<Vec<i64>> {
  use sea_orm::{ConnectionTrait, DatabaseBackend, Statement};

  let rows = state
    .db_admin
    .query_all(Statement::from_sql_and_values(
      DatabaseBackend::MySql,
      "SELECT DISTINCT rm.menu_id \
         FROM sys_role_menu rm \
         INNER JOIN sys_role r ON r.role_id = rm.role_id \
         INNER JOIN sys_user_role ur ON ur.role_id = r.role_id \
         WHERE ur.user_id = ? AND r.del_flag = '0' AND r.status = '0'",
      [sea_orm::Value::BigInt(Some(user_id))],
    ))
    .await
    .db_err()?;
  Ok(rows
    .iter()
    .filter_map(|row| row.try_get::<i64>("", "menu_id").ok())
    .collect())
}

fn filter_disabled_menu_tree(menus: Vec<sys_menu::Model>) -> Vec<sys_menu::Model> {
  let menu_map: std::collections::HashMap<i64, &sys_menu::Model> =
    menus.iter().map(|menu| (menu.menu_id, menu)).collect();
  menus
    .iter()
    .filter(|menu| !has_disabled_menu_ancestor(menu, &menu_map))
    .cloned()
    .collect()
}

fn has_disabled_menu_ancestor(
  menu: &sys_menu::Model,
  menu_map: &std::collections::HashMap<i64, &sys_menu::Model>,
) -> bool {
  let mut current_parent_id = menu.parent_id;
  let mut visited = std::collections::HashSet::new();
  while let Some(parent_id) = current_parent_id {
    if parent_id == 0 || !visited.insert(parent_id) {
      break;
    }
    let Some(parent) = menu_map.get(&parent_id) else {
      break;
    };
    if parent.status == "1" {
      return true;
    }
    current_parent_id = parent.parent_id;
  }
  false
}

// User-Agent 解析（woothee）
fn parse_user_agent(ua: &str) -> (String, String) {
  let result = woothee::parser::Parser::new().parse(ua);
  match result {
    Some(r) => (r.name.to_string(), r.os.to_string()),
    None => ("Unknown".to_string(), "Unknown".to_string()),
  }
}
