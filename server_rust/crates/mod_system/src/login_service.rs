use fred::interfaces::LuaInterface;
use fred::prelude::*;
use sea_orm::{ColumnTrait, EntityTrait, QueryFilter};
use tokio_stream::StreamExt;

use crate::entities::{sys_dept, sys_menu, sys_user};
use qadmin_middleware::auth_cache::{cache_admin_fields, load_admin_permission_cache};
use qadmin_core::auth::AdminClaims;
use qadmin_core::crypto::check_bcrypt_async;
use qadmin_core::error::{AppError, AppResult, IntoCacheError, IntoDatabaseError};
use qadmin_core::redis_keys;
use qadmin_infra::app_state::AppState;

use crate::login_dto::{RouterMetaVo, RouterVo};
use crate::login_log_service::LoginLogResult;
use crate::parse_user_agent;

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
    tenant_id: Option<i32>,
  ) -> AppResult<sys_user::Model> {
    let mut query = sys_user::Entity::find()
      .filter(sys_user::Column::UserName.eq(username))
      .filter(sys_user::Column::DelFlag.eq("0"));
    if let Some(tid) = tenant_id {
      query = query.filter(sys_user::Column::TenantId.eq(tid));
    }
    let user = query
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest("用户不存在或密码错误".into()))?;

    if user.status == "1" {
      return Err(AppError::BadRequest("用户已停用".into()));
    }

    if qadmin_mod_base_tenant::tenant_context::is_enabled() {
      qadmin_mod_base_tenant::tenant_service::TenantService::valid_tenant(state, user.tenant_id).await?;
    }

    if !check_bcrypt_async(password.to_string(), user.password.clone()).await {
      return Err(AppError::BadRequest("用户不存在或密码错误".into()));
    }

    Ok(user)
  }

  // 生成 JWT token
  pub fn generate_token(state: &AppState, user_id: i64, pv: i32, session_id: &str, tenant_id: i32) -> AppResult<String> {
    let sat = jsonwebtoken::get_current_timestamp();
    let claims = AdminClaims {
      user_id,
      pv,
      iat: sat,
      sat,
      idle: state.config.jwt.idle_period,
      exp: sat + state.config.jwt.token_period,
      sid: Some(session_id.to_string()),
      tenant_id,
    };
    let key = jsonwebtoken::EncodingKey::from_secret(state.config.jwt.secret.as_bytes())
      .map_err(|e| AppError::Internal(format!("JWT 密钥无效: {e}")))?;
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
    let token = Self::cache_user_session(state, &user, pv, ip, user_agent, &log_result).await?;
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
    pv: i32,
    ip: &str,
    user_agent: &str,
    log_result: &LoginLogResult,
  ) -> AppResult<String> {
    let user_id = user.user_id;
    let mut fields = vec![
      (redis_keys::admin_name(user_id), user.user_name.clone()),
      (redis_keys::admin_nick_name(user_id), user.nick_name.clone()),
    ];

    // 查询并缓存部门信息（无部门时显式清理旧缓存键，对齐 Go/NestJS 跨栈契约）
    let mut dept_name = String::new();
    let has_dept = matches!(user.dept_id, Some(did) if did > 0);
    if let Some(dept_id) = user.dept_id.filter(|&did| did > 0) {
      let dept = sys_dept::Entity::find_by_id(dept_id as i64)
        .one(&state.db_admin)
        .await
        .db_err()?;
      if let Some(dept) = dept {
        dept_name = dept.dept_name.clone();
      }
      fields.push((redis_keys::admin_dept_id(user_id), dept_id.to_string()));
      fields.push((redis_keys::admin_dept_name(user_id), dept_name.clone()));
    }
    cache_admin_fields(state, fields).await?;
    if !has_dept {
      let _: () = state
        .redis
        .del(vec![
          redis_keys::admin_dept_id(user_id),
          redis_keys::admin_dept_name(user_id),
        ])
        .await
        .cache_err()?;
    }
    load_admin_permission_cache(state, user_id).await?;

    let session_id = &uuid::Uuid::new_v4().simple().to_string()[..12];
    let token_key = if state.config.app.is_demo_env || user.allow_multi_session == Some(1) {
      redis_keys::admin_session_token(user_id, session_id)
    } else {
      Self::clear_sessions(state, user_id).await?;
      redis_keys::admin_token(user_id)
    };
    let token = Self::generate_token(state, user_id, pv, session_id, user.tenant_id)?;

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
    // 只在密码版本仍匹配时一起写入凭据和在线记录，两个键共享空闲截止时间。
    const ISSUE_SESSION: &str = r#"
      if redis.call('GET', KEYS[3]) ~= ARGV[3] then return 0 end
      redis.call('SET', KEYS[1], ARGV[1], 'EX', ARGV[4])
      redis.call('SET', KEYS[2], ARGV[2], 'EX', ARGV[4])
      return 1
    "#;
    let issued: i64 = state.redis.eval(
      ISSUE_SESSION,
      vec![token_key, online_key, redis_keys::admin_version(user_id)],
      vec![token.clone(), online_data.to_string(), pv.to_string(), state.config.jwt.idle_period.to_string()],
    ).await.cache_err()?;
    if issued == 0 {
      return Err(AppError::Unauthorized("用户信息已被修改，请重新登录".into()));
    }
    Ok(token)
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
    // 判断是否平台超级管理员（对齐 auth_cache 的租户0 + admin 锚点判定）
    let cache = load_admin_permission_cache(state, user_id).await?;
    let is_admin = cache.permissions.iter().any(|perm| perm == "*:*:*");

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

  // 按原凭据撤销该设备，迟到的退出请求不能删除随后登录的新凭据。
  pub async fn revoke_session(
    state: &AppState, user_id: i64, session_id: Option<&str>, token: &str,
  ) -> AppResult<()> {
    const REVOKE_SESSION: &str = r#"
      local removed = redis.call('SREM', KEYS[1], ARGV[1])
      if redis.call('GET', KEYS[2]) == ARGV[1] then removed = redis.call('DEL', KEYS[2]) end
      if KEYS[4] and redis.call('GET', KEYS[4]) == ARGV[1] then removed = redis.call('DEL', KEYS[4]) end
      if removed > 0 or KEYS[4] then redis.call('DEL', KEYS[3]) end
      return removed
    "#;
    let mut keys = vec![redis_keys::admin_tokens(user_id), redis_keys::admin_token(user_id)];
    if let Some(sid) = session_id {
      keys.push(redis_keys::admin_online_session(user_id, sid));
      keys.push(redis_keys::admin_session_token(user_id, sid));
    } else {
      keys.push(redis_keys::admin_online(user_id));
    }
    let _: i64 = state.redis.eval(REVOKE_SESSION, keys, vec![token]).await.cache_err()?;
    Ok(())
  }

  // 全设备强退及切换单设备时，旧 Set 和独立凭据都必须撤销，不能只清在线列表。
  pub async fn clear_sessions(state: &AppState, user_id: i64) -> AppResult<()> {
    let mut keys = vec![
      redis_keys::admin_token(user_id), redis_keys::admin_tokens(user_id), redis_keys::admin_online(user_id),
    ];
    for pattern in [
      redis_keys::admin_session_token_scan_pattern(user_id), redis_keys::admin_online_scan_pattern(user_id),
    ] {
      let mut stream = state.redis.next().scan_buffered(pattern, Some(200), None);
      while let Some(result) = stream.next().await {
        keys.push(result.cache_err()?.as_str_lossy().to_string());
        if keys.len() == 200 {
          state.redis.del::<(), _>(std::mem::take(&mut keys)).await.cache_err()?;
        }
      }
    }
    if !keys.is_empty() {
      state.redis.del::<(), _>(keys).await.cache_err()?;
    }
    Ok(())
  }

  // 生成简易验证码（数字运算）
  pub fn generate_captcha() -> (String, String) {
    use rand::RngExt;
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
    .query_all_raw(Statement::from_sql_and_values(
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
