use fred::interfaces::{KeysInterface, LuaInterface};
use sea_orm::{DatabaseBackend, FromQueryResult, Statement};
use serde::Serialize;

use qadmin_core::error::{AppError, AppResult, IntoCacheError, IntoDatabaseError};
use qadmin_core::redis_keys;
use qadmin_infra::app_state::AppState;

// 从 Redis 读取当前管理员用户名，未命中时按自定义回退生成
pub async fn get_admin_user_name_or<F>(state: &AppState, user_id: i64, fallback: F) -> String
where
  F: FnOnce() -> String,
{
  state
    .redis
    .get::<Option<String>, _>(&redis_keys::admin_name(user_id))
    .await
    .ok()
    .flatten()
    .filter(|s| !s.is_empty())
    .unwrap_or_else(fallback)
}

// 从 Redis 读取当前管理员用户名，未命中时回退 "admin"
pub async fn get_admin_user_name(state: &AppState, user_id: i64) -> String {
  get_admin_user_name_or(state, user_id, || "admin".to_string()).await
}

#[derive(Debug, FromQueryResult)]
struct ActiveUserRow {
  #[allow(dead_code)]
  user_id: i64,
  tenant_id: i32,
}

#[derive(Debug, FromQueryResult, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct CachedRole {
  pub role_id: i64,
  pub role_name: String,
  pub role_key: String,
  pub role_sort: i32,
  pub data_scope: String,
  pub menu_check_strictly: Option<bool>,
  pub dept_check_strictly: Option<bool>,
  pub status: String,
  pub del_flag: String,
  #[serde(skip_serializing)]
  pub tenant_id: i32,
}

#[derive(Debug, FromQueryResult)]
struct MenuPermissionRow {
  menu_id: i64,
  parent_id: Option<i64>,
  status: String,
  perms: Option<String>,
}

pub struct AdminPermissionCache {
  pub role_keys: Vec<String>,
  pub permissions: Vec<String>,
}

fn has_platform_super_admin_role(user_tenant_id: i32, roles: &[CachedRole]) -> bool {
  user_tenant_id == 0
    && roles
      .iter()
      .any(|role| role.tenant_id == 0 && role.role_key == "admin")
}

pub async fn load_admin_permission_cache(
  state: &AppState,
  user_id: i64,
) -> AppResult<AdminPermissionCache> {
  let user = ActiveUserRow::find_by_statement(Statement::from_sql_and_values(
    DatabaseBackend::MySql,
    "SELECT user_id, tenant_id FROM sys_user WHERE user_id = ? AND del_flag = '0' AND status = '0' LIMIT 1",
    [sea_orm::Value::BigInt(Some(user_id))],
  ))
  .one(&state.db_admin)
  .await
  .db_err()?;
  let Some(user) = user else {
    return Err(AppError::Unauthorized("用户信息已被修改".into()));
  };

  let roles = CachedRole::find_by_statement(Statement::from_sql_and_values(
    DatabaseBackend::MySql,
    "SELECT r.role_id, r.role_name, r.role_key, r.role_sort, r.data_scope, \
            r.menu_check_strictly, r.dept_check_strictly, r.status, r.del_flag, r.tenant_id \
       FROM sys_role r \
       INNER JOIN sys_user_role ur ON ur.role_id = r.role_id \
       WHERE ur.user_id = ? AND r.del_flag = '0' AND r.status = '0'",
    [sea_orm::Value::BigInt(Some(user_id))],
  ))
  .all(&state.db_admin)
  .await
  .db_err()?;

  let role_keys: Vec<String> = roles.iter().map(|role| role.role_key.clone()).collect();
  let permissions = if has_platform_super_admin_role(user.tenant_id, &roles) {
    vec!["*:*:*".to_string()]
  } else {
    let menus = MenuPermissionRow::find_by_statement(Statement::from_sql_and_values(
      DatabaseBackend::MySql,
      "SELECT m.menu_id, m.parent_menu_id AS parent_id, m.status, \
              CASE WHEN rm.menu_id IS NULL THEN NULL ELSE m.perms END AS perms \
         FROM sys_menu m \
         LEFT JOIN sys_role_menu rm ON rm.menu_id = m.menu_id \
           AND rm.role_id IN ( \
             SELECT r.role_id FROM sys_role r \
             INNER JOIN sys_user_role ur ON ur.role_id = r.role_id \
             WHERE ur.user_id = ? AND r.del_flag = '0' AND r.status = '0' \
           )",
      [sea_orm::Value::BigInt(Some(user_id))],
    ))
    .all(&state.db_admin)
    .await
    .db_err()?;
    permissions_from_menus(menus)
  };

  cache_admin_permissions(state, user_id, &roles, &role_keys, &permissions).await?;
  Ok(AdminPermissionCache {
    role_keys,
    permissions,
  })
}

fn permissions_from_menus(menus: Vec<MenuPermissionRow>) -> Vec<String> {
  let menu_map: std::collections::HashMap<i64, &MenuPermissionRow> =
    menus.iter().map(|menu| (menu.menu_id, menu)).collect();
  let mut permissions = Vec::new();
  for menu in &menus {
    if menu.status != "0" || has_disabled_ancestor(menu, &menu_map) {
      continue;
    }
    if let Some(perms) = &menu.perms {
      if perms.is_empty() {
        continue;
      }
      if !permissions.contains(perms) {
        permissions.push(perms.clone());
      }
    }
  }
  permissions
}

fn has_disabled_ancestor(
  menu: &MenuPermissionRow,
  menu_map: &std::collections::HashMap<i64, &MenuPermissionRow>,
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

async fn cache_admin_permissions(
  state: &AppState,
  user_id: i64,
  roles: &[CachedRole],
  role_keys: &[String],
  permissions: &[String],
) -> AppResult<()> {
  let roles_json = serde_json::to_string(roles)
    .map_err(|e| AppError::Internal(format!("角色缓存序列化失败: {e}")))?;
  let role_keys_json = serde_json::to_string(role_keys)
    .map_err(|e| AppError::Internal(format!("角色标识缓存序列化失败: {e}")))?;
  let permissions_json = serde_json::to_string(permissions)
    .map_err(|e| AppError::Internal(format!("权限缓存序列化失败: {e}")))?;
  cache_admin_fields(state, vec![
    (redis_keys::admin_roles(user_id), roles_json),
    (redis_keys::admin_role_keys(user_id), role_keys_json),
    (redis_keys::admin_permissions(user_id), permissions_json),
  ]).await
}

// 共享权限与资料更新时，保留其他设备和存量会话更长的缓存寿命。
pub async fn cache_admin_fields(state: &AppState, fields: Vec<(String, String)>) -> AppResult<()> {
  const CACHE_FIELDS: &str = r#"
    for i = 1, #KEYS do
      local ttl = math.max(redis.call('TTL', KEYS[i]), tonumber(ARGV[#KEYS + 1]))
      redis.call('SET', KEYS[i], ARGV[i], 'EX', ttl)
    end
    return 1
  "#;
  let (keys, mut values): (Vec<_>, Vec<_>) = fields.into_iter().unzip();
  values.push(state.config.jwt.idle_period.to_string());
  let _: i64 = state.redis.eval(CACHE_FIELDS, keys, values).await.cache_err()?;
  Ok(())
}

#[cfg(test)]
mod tests {
  use super::{has_platform_super_admin_role, CachedRole};

  fn role(role_key: &str, tenant_id: i32) -> CachedRole {
    CachedRole {
      role_id: 1,
      role_name: role_key.to_string(),
      role_key: role_key.to_string(),
      role_sort: 1,
      data_scope: "1".to_string(),
      menu_check_strictly: Some(true),
      dept_check_strictly: Some(true),
      status: "0".to_string(),
      del_flag: "0".to_string(),
      tenant_id,
    }
  }

  #[test]
  fn platform_super_admin_requires_tenant_zero_for_both_user_and_role() {
    assert!(has_platform_super_admin_role(0, &[role("admin", 0)]));
    assert!(!has_platform_super_admin_role(2, &[role("admin", 2)]));
    assert!(!has_platform_super_admin_role(0, &[role("admin", 2)]));
    assert!(!has_platform_super_admin_role(2, &[role("admin", 0)]));
    assert!(!has_platform_super_admin_role(0, &[role("common", 0)]));
  }
}
