use axum::body::Body;
use axum::extract::{MatchedPath, State};
use axum::http::Request;
use axum::middleware::Next;
use axum::response::{IntoResponse, Response};

use qadmin_core::auth::{CurrentUser, RouteMetadata};
use qadmin_core::error::IntoCacheError;
use qadmin_core::perm_registry;
use qadmin_core::redis_keys;
use qadmin_infra::app_state::AppState;

use fred::prelude::*;

// 注入到请求 Extension 中，Service 层可取出
#[derive(Debug, Clone)]
pub struct DataScopeSql(pub String);

pub async fn data_scope_middleware(
  State(state): State<AppState>,
  mut req: Request<Body>,
  next: Next,
) -> Response {
  // 优先读 per-route Extension，读不到则从全局 registry 按 MatchedPath 查找
  let meta = req
    .extensions()
    .get::<RouteMetadata>()
    .cloned()
    .unwrap_or_else(|| {
      let method = req.method().as_str();
      let matched = req.extensions().get::<MatchedPath>().map(|p| p.as_str()).unwrap_or("");
      let path = matched.strip_prefix("/api").unwrap_or(matched);
      perm_registry::lookup(&perm_registry::make_key(method, path)).unwrap_or_default()
    });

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

  if roles.iter().any(|r| r.get("roleKey").and_then(|v| v.as_str()) == Some("admin")) {
    return next.run(req).await;
  }

  let dept_alias = &ds_opt.dept_alias;
  let user_alias = &ds_opt.user_alias;
  let mut conditions: Vec<String> = Vec::new();

  for role in &roles {
    let scope = role
      .get("dataScope")
      .and_then(|v| v.as_str())
      .unwrap_or("5");
    match scope {
      "1" => {
        return next.run(req).await;
      } // 全部数据
      "2" => {
        // 自定义部门
        let role_id = role.get("roleId").and_then(|v| v.as_i64()).unwrap_or(0);
        conditions.push(format!(
          "{dept_alias}.dept_id IN (SELECT rd.dept_id FROM sys_role_dept rd INNER JOIN sys_dept d ON d.dept_id = rd.dept_id AND d.del_flag = '0' AND d.status = '0' WHERE rd.role_id = {role_id})"
        ));
      }
      "3" => {
        // 本部门；无部门则降级为仅本人（对齐 NestJS hasDept=false 分支）
        let dept_id_key = redis_keys::admin_dept_id(user.user_id);
        match state
          .redis
          .get::<Option<String>, _>(&dept_id_key)
          .await
          .cache_err()
        {
          Ok(Some(did)) => conditions.push(format!("{dept_alias}.dept_id = {did}")),
          _ => conditions.push(format!("{user_alias}.user_id = {}", user.user_id)),
        }
      }
      "4" => {
        // 本部门及以下；无部门则降级为仅本人（对齐 NestJS hasDept=false 分支）
        let dept_id_key = redis_keys::admin_dept_id(user.user_id);
        match state
          .redis
          .get::<Option<String>, _>(&dept_id_key)
          .await
          .cache_err()
        {
          Ok(Some(did)) => conditions.push(format!(
                        "{dept_alias}.dept_id IN (WITH RECURSIVE dept_tree AS (SELECT dept_id FROM sys_dept WHERE dept_id = {did} AND del_flag = '0' AND status = '0' UNION ALL SELECT d.dept_id FROM sys_dept d INNER JOIN dept_tree dt ON d.parent_dept_id = dt.dept_id WHERE d.del_flag = '0' AND d.status = '0') SELECT dept_id FROM dept_tree)"
                    )),
          _ => conditions.push(format!("{user_alias}.user_id = {}", user.user_id)),
        }
      }
      _ => {
        // 仅本人
        conditions.push(format!("{user_alias}.user_id = {}", user.user_id));
      }
    }
  }

  // fail-closed: 无角色数据权限且非 admin 时，默认仅本人数据
  if conditions.is_empty() {
    let is_admin = roles
      .iter()
      .any(|r| r.get("roleKey").and_then(|v| v.as_str()) == Some("admin"));
    if !is_admin {
      conditions.push(format!("{user_alias}.user_id = {}", user.user_id));
    }
  }

  if !conditions.is_empty() {
    req
      .extensions_mut()
      .insert(DataScopeSql(format!("({})", conditions.join(" OR "))));
  }

  next.run(req).await
}
