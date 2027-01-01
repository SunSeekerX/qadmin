use axum::body::Body;
use axum::extract::State;
use axum::http::Request;
use axum::middleware::Next;
use axum::response::{IntoResponse, Response};

use qadmin_core::auth::CurrentUser;
use qadmin_core::error::IntoCacheError;
use qadmin_core::redis_keys;
use qadmin_infra::app_state::AppState;

use fred::prelude::*;

// 注入到请求 Extension 中，Service 层可取出
#[derive(Debug, Clone)]
pub struct DataScopeSql(pub String);

// 解析 Redis 中缓存的 dept_id：兼容缺失(None)、空串("")、非正整数("0")，统一视为无部门，防拼接出非法 SQL
pub fn parse_valid_dept_id(raw: Option<&str>) -> Option<i64> {
  raw
    .map(str::trim)
    .filter(|s| !s.is_empty())
    .and_then(|s| s.parse::<i64>().ok())
    .filter(|&id| id > 0)
}

pub fn build_data_scope_sql(
  roles: &[serde_json::Value],
  dept_id: Option<i64>,
  user_id: i64,
  dept_alias: &str,
  user_alias: &str,
) -> Option<String> {
  if roles
    .iter()
    .any(|r| r.get("roleKey").and_then(|v| v.as_str()) == Some("admin"))
  {
    return None;
  }

  let mut conditions: Vec<String> = Vec::new();
  let self_cond = || -> String {
    if user_alias.is_empty() {
      "1 = 0".to_string()
    } else {
      format!("{user_alias}.user_id = {user_id}")
    }
  };

  for role in roles {
    let scope = role
      .get("dataScope")
      .and_then(|v| v.as_str())
      .unwrap_or("5");
    match scope {
      "1" => return None, // 全部数据
      "2" => {
        // 自定义部门
        let role_id = role.get("roleId").and_then(|v| v.as_i64()).unwrap_or(0);
        conditions.push(format!(
          "{dept_alias}.dept_id IN (SELECT rd.dept_id FROM sys_role_dept rd INNER JOIN sys_dept d ON d.dept_id = rd.dept_id AND d.del_flag = '0' AND d.status = '0' WHERE rd.role_id = {role_id})"
        ));
      }
      "3" => {
        // 本部门；无部门则降级为仅本人（对齐 Go/NestJS hasDept=false 分支）
        if let Some(did) = dept_id {
          conditions.push(format!("{dept_alias}.dept_id = {did}"));
        } else {
          conditions.push(self_cond());
        }
      }
      "4" => {
        // 本部门及以下；无部门则降级为仅本人（对齐 Go/NestJS hasDept=false 分支）
        if let Some(did) = dept_id {
          conditions.push(format!(
            "{dept_alias}.dept_id IN (WITH RECURSIVE dept_tree AS (SELECT dept_id FROM sys_dept WHERE dept_id = {did} AND del_flag = '0' AND status = '0' UNION ALL SELECT d.dept_id FROM sys_dept d INNER JOIN dept_tree dt ON d.parent_dept_id = dt.dept_id WHERE d.del_flag = '0' AND d.status = '0') SELECT dept_id FROM dept_tree)"
          ));
        } else {
          conditions.push(self_cond());
        }
      }
      _ => {
        // 仅本人
        conditions.push(self_cond());
      }
    }
  }

  // fail-closed: 无角色数据权限且非 admin 时，默认仅本人数据
  if conditions.is_empty() {
    conditions.push(self_cond());
  }

  Some(format!("({})", conditions.join(" OR ")))
}

pub async fn data_scope_middleware(
  State(state): State<AppState>,
  mut req: Request<Body>,
  next: Next,
) -> Response {
  let meta = crate::resolve_route_meta(&req, &state.config.app.api_prefix);

  let Some(ds_opt) = &meta.data_scope else {
    return next.run(req).await;
  };

  let Some(user) = req.extensions().get::<CurrentUser>().cloned() else {
    return next.run(req).await;
  };

  let role_key = redis_keys::admin_roles(user.user_id);
  let raw: Option<String> = match state
    .redis
    .get::<Option<String>, _>(&role_key)
    .await
    .cache_err()
  {
    Ok(v) => v,
    Err(_) => {
      return axum::Json(serde_json::json!({
        "code": 401,
        "msg": "登录状态已过期"
      }))
      .into_response();
    }
  };

  let roles: Vec<serde_json::Value> = raw
    .and_then(|s| serde_json::from_str(&s).ok())
    .unwrap_or_default();

  if roles
    .iter()
    .any(|r| r.get("roleKey").and_then(|v| v.as_str()) == Some("admin"))
  {
    return next.run(req).await;
  }

  let needs_dept = roles.iter().any(|r| {
    matches!(
      r.get("dataScope").and_then(|v| v.as_str()),
      Some("3") | Some("4")
    )
  });
  let valid_dept_id = if needs_dept {
    let dept_id_key = redis_keys::admin_dept_id(user.user_id);
    let raw_dept = state
      .redis
      .get::<Option<String>, _>(&dept_id_key)
      .await
      .ok()
      .flatten();
    parse_valid_dept_id(raw_dept.as_deref())
  } else {
    None
  };

  if let Some(sql) = build_data_scope_sql(
    &roles,
    valid_dept_id,
    user.user_id,
    &ds_opt.dept_alias,
    &ds_opt.user_alias,
  ) {
    req.extensions_mut().insert(DataScopeSql(sql));
  }

  next.run(req).await
}

#[cfg(test)]
mod tests {
  use super::*;
  use serde_json::json;

  #[test]
  fn parse_valid_dept_id_rejects_empty_zero_and_garbage() {
    assert_eq!(parse_valid_dept_id(None), None);
    assert_eq!(parse_valid_dept_id(Some("")), None);
    assert_eq!(parse_valid_dept_id(Some("   ")), None);
    assert_eq!(parse_valid_dept_id(Some("0")), None);
    assert_eq!(parse_valid_dept_id(Some("-5")), None);
    assert_eq!(parse_valid_dept_id(Some("1; DROP TABLE sys_dept")), None);
    assert_eq!(parse_valid_dept_id(Some("42")), Some(42));
    assert_eq!(parse_valid_dept_id(Some(" 101 ")), Some(101));
  }

  #[test]
  fn deptless_user_degrades_to_self_without_sql_syntax_error() {
    let roles = vec![
      json!({ "roleId": 2, "roleKey": "common", "dataScope": "3" }),
      json!({ "roleId": 3, "roleKey": "sub", "dataScope": "4" }),
    ];
    let sql = build_data_scope_sql(&roles, parse_valid_dept_id(Some("")), 7, "dept", "user")
      .expect("non-admin must receive fail-closed scope");
    assert_eq!(sql, "(user.user_id = 7 OR user.user_id = 7)");
    assert!(!sql.contains("dept_id = )"));
    assert!(!sql.contains("dept_id =  AND"));
  }
}
