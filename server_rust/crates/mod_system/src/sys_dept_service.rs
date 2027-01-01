use sea_orm::sea_query::Expr;
use sea_orm::*;
use std::collections::HashSet;

use crate::entities::{sys_dept, sys_role_dept};
use crate::sys_user_service::UserService;
use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::time_utils;
use qadmin_core::tree::build_tree;
use qadmin_infra::app_state::AppState;
use qadmin_mod_base_tenant::tenant_context;

use crate::system_dto::{
  CreateDeptBody, DeptListItem, DeptListQuery, DeptSelectNode, RoleDeptTreeselectData,
  UpdateDeptBody,
};

pub struct DeptService;

// 判断将 node_id 挂到目标父节点下是否会形成环（parent_mpath 包含自身 .node_id.）
pub fn has_cycle_mpath(parent_mpath: &str, node_id: i64) -> bool {
  format!(".{parent_mpath}").contains(&format!(".{node_id}."))
}

// 精确前缀替换（用于纯函数单测与模型对照，SQL 侧对应 CONCAT(new, SUBSTRING(mpath, CHAR_LENGTH(old) + 1))）
pub fn rewrite_mpath_prefix(mpath: &str, old_prefix: &str, new_prefix: &str) -> String {
  if let Some(rest) = mpath.strip_prefix(old_prefix) {
    format!("{new_prefix}{rest}")
  } else {
    mpath.to_string()
  }
}

impl DeptService {
  // 清除该部门及子部门下所有用户的权限缓存（对齐 Go/NestJS clearDeptUserCache）
  async fn clear_dept_user_cache(state: &AppState, dept_id: i64) -> AppResult<()> {
    use sea_orm::{ConnectionTrait, DatabaseBackend, Statement};
    let rows = state
      .db_admin
      .query_all_raw(Statement::from_sql_and_values(
        DatabaseBackend::MySql,
        "SELECT DISTINCT u.user_id FROM sys_user u \
         INNER JOIN sys_dept d ON u.dept_dept_id = d.dept_id \
         WHERE u.del_flag = '0' AND CONCAT('.', d.mpath) LIKE ?",
        [sea_orm::Value::String(Some(format!("%.{dept_id}.%")))],
      ))
      .await
      .db_err()?;
    for row in rows {
      if let Ok(user_id) = row.try_get::<i64>("", "user_id") {
        UserService::clear_all_user_cache(state, user_id).await?;
      }
    }
    Ok(())
  }

  // 返回扁平列表（前端构建树）
  pub async fn list(state: &AppState, query: &DeptListQuery) -> AppResult<Vec<DeptListItem>> {
    let mut select = sys_dept::Entity::find().filter(sys_dept::Column::DelFlag.eq("0"));

    // 租户隔离（对齐 NestJS tenantWhere）
    if let Some(tid) = tenant_context::tenant_filter_id() {
      select = select.filter(sys_dept::Column::TenantId.eq(tid));
    }
    if let Some(ref name) = query.dept_name {
      select = select.filter(sys_dept::Column::DeptName.contains(name));
    }
    if let Some(ref status) = query.status {
      select = select.filter(sys_dept::Column::Status.eq(status));
    }

    let rows = select
      .order_by_asc(sys_dept::Column::ParentId)
      .order_by_asc(sys_dept::Column::OrderNum)
      .all(&state.db_admin)
      .await
      .db_err()?;

    Ok(rows
      .into_iter()
      .map(DeptListItem::from_model)
      .collect())
  }

  pub async fn detail(state: &AppState, dept_id: i64) -> AppResult<DeptListItem> {
    let mut q = sys_dept::Entity::find_by_id(dept_id);
    if let Some(tid) = tenant_context::tenant_filter_id() {
      q = q.filter(sys_dept::Column::TenantId.eq(tid));
    }
    let dept = q
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("部门不存在".into()))?;
    Ok(DeptListItem::from_model(dept))
  }

  pub async fn add(state: &AppState, body: CreateDeptBody, create_by: &str) -> AppResult<()> {
    let now = time_utils::now_utc();
    // 归一化 parent_id: 0/None => None（对齐 NestJS/Go）
    let normalized_parent_id = body.parent_id.filter(|&pid| pid > 0);
    let parent_mpath = if let Some(pid) = normalized_parent_id {
      let mut pq = sys_dept::Entity::find_by_id(pid).filter(sys_dept::Column::DelFlag.eq("0"));
      if let Some(tid) = tenant_context::tenant_filter_id() {
        pq = pq.filter(sys_dept::Column::TenantId.eq(tid));
      }
      let parent = pq
        .one(&state.db_admin)
        .await
        .db_err()?
        .ok_or_else(|| AppError::BadRequest("父部门不存在".into()))?;
      parent.mpath
    } else {
      String::new()
    };

    let txn = state.db_admin.begin().await.db_err()?;
    let dept = sys_dept::ActiveModel {
      parent_id: Set(normalized_parent_id),
      mpath: Set(String::new()),
      dept_name: Set(body.dept_name),
      order_num: Set(body.order_num.unwrap_or(0)),
      leader: Set(body.leader),
      phone: Set(body.phone),
      email: Set(body.email),
      status: Set(body.status.unwrap_or_else(|| "0".to_string())),
      del_flag: Set("0".to_string()),
      tenant_id: Set(tenant_context::tenant_for_insert()),
      create_by: Set(Some(create_by.to_string())),
      update_by: Set(Some(create_by.to_string())),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(body.remark.or(Some(String::new()))),
      ..Default::default()
    };

    let inserted = sys_dept::Entity::insert(dept)
      .exec(&txn)
      .await
      .db_err()?;
    let new_id = inserted.last_insert_id;
    let new_mpath = format!("{parent_mpath}{new_id}.");
    sys_dept::Entity::update_many()
      .col_expr(sys_dept::Column::Mpath, Expr::value(&new_mpath))
      .filter(sys_dept::Column::DeptId.eq(new_id))
      .exec(&txn)
      .await
      .db_err()?;
    txn.commit().await.db_err()?;
    Ok(())
  }

  pub async fn update(state: &AppState, body: UpdateDeptBody, update_by: &str) -> AppResult<()> {
    let dept_id = body.dept_id;
    let mut find = sys_dept::Entity::find_by_id(dept_id);
    if let Some(tid) = tenant_context::tenant_filter_id() {
      find = find.filter(sys_dept::Column::TenantId.eq(tid));
    }
    let dept = find
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("部门不存在".into()))?;

    let old_mpath = dept.mpath.clone();
    let old_status = dept.status.clone();
    let effective_parent_id = body
      .parent_id
      .map(|pid| if pid > 0 { Some(pid) } else { None })
      .unwrap_or(dept.parent_id);

    let parent_mpath = if let Some(pid) = effective_parent_id {
      if pid == dept_id {
        return Err(AppError::BadRequest("不能将部门挂载到自身或其子部门下".into()));
      }
      let mut pq = sys_dept::Entity::find_by_id(pid).filter(sys_dept::Column::DelFlag.eq("0"));
      if let Some(tid) = tenant_context::tenant_filter_id() {
        pq = pq.filter(sys_dept::Column::TenantId.eq(tid));
      }
      let parent = pq
        .one(&state.db_admin)
        .await
        .db_err()?
        .ok_or_else(|| AppError::BadRequest("父部门不存在".into()))?;
      // 防循环：不能挂到自身或子孙下（对齐 Go/NestJS）
      if has_cycle_mpath(&parent.mpath, dept_id) {
        return Err(AppError::BadRequest("不能将部门挂载到自身或其子部门下".into()));
      }
      parent.mpath
    } else {
      String::new()
    };

    let new_mpath = format!("{parent_mpath}{dept_id}.");
    let new_status = body.status.clone().unwrap_or_else(|| old_status.clone());
    let now = time_utils::now_utc();

    let txn = state.db_admin.begin().await.db_err()?;
    let mut active: sys_dept::ActiveModel = dept.into();
    if let Some(pid) = body.parent_id {
      active.parent_id = Set(if pid > 0 { Some(pid) } else { None });
    }
    if let Some(name) = body.dept_name {
      active.dept_name = Set(name);
    }
    if let Some(num) = body.order_num {
      active.order_num = Set(num);
    }
    if body.leader.is_some() {
      active.leader = Set(body.leader);
    }
    if body.phone.is_some() {
      active.phone = Set(body.phone);
    }
    if body.email.is_some() {
      active.email = Set(body.email);
    }
    if let Some(status) = body.status {
      active.status = Set(status);
    }
    if body.remark.is_some() {
      active.remark = Set(body.remark);
    }
    active.mpath = Set(new_mpath.clone());
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);

    active.update(&txn).await.db_err()?;

    // 改父级时同步刷新所有子孙的 mpath 精确前缀（禁止 REPLACE 全局子串替换，防 1.21. 被误改为 9.1.29.1.）
    if old_mpath != new_mpath && !old_mpath.is_empty() {
      use sea_orm::{ConnectionTrait, DatabaseBackend, Statement};
      txn
        .execute_raw(Statement::from_sql_and_values(
          DatabaseBackend::MySql,
          "UPDATE sys_dept SET mpath = CONCAT(?, SUBSTRING(mpath, CHAR_LENGTH(?) + 1)) WHERE mpath LIKE ? AND dept_id != ?",
          [
            new_mpath.clone().into(),
            old_mpath.clone().into(),
            format!("{old_mpath}%").into(),
            dept_id.into(),
          ],
        ))
        .await
        .db_err()?;
    }
    txn.commit().await.db_err()?;

    if new_status != old_status || old_mpath != new_mpath {
      Self::clear_dept_user_cache(state, dept_id).await?;
    }
    Ok(())
  }

  pub async fn remove(state: &AppState, dept_id: i64) -> AppResult<()> {
    // 检查是否有子部门（按租户过滤）
    let mut cq = sys_dept::Entity::find()
      .filter(sys_dept::Column::ParentId.eq(dept_id))
      .filter(sys_dept::Column::DelFlag.eq("0"));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      cq = cq.filter(sys_dept::Column::TenantId.eq(tid));
    }
    let child_count = cq.count(&state.db_admin).await.db_err()?;
    if child_count > 0 {
      return Err(AppError::BadRequest("存在子部门，不允许删除".into()));
    }

    // 逻辑删除（按租户过滤，防跨租户删除）
    let mut find = sys_dept::Entity::find_by_id(dept_id);
    if let Some(tid) = tenant_context::tenant_filter_id() {
      find = find.filter(sys_dept::Column::TenantId.eq(tid));
    }
    let dept = find.one(&state.db_admin).await.db_err()?;
    if let Some(d) = dept {
      let now = time_utils::now_utc();
      let mut active: sys_dept::ActiveModel = d.into();
      active.del_flag = Set("2".to_string());
      active.update_time = Set(now);
      active.update(&state.db_admin).await.db_err()?;
      Self::clear_dept_user_cache(state, dept_id).await?;
    }
    Ok(())
  }

  // 查询部门下拉树（{id, label, children}），按租户隔离
  pub async fn treeselect(
    state: &AppState,
  ) -> AppResult<Vec<qadmin_core::tree::TreeNode<DeptSelectNode>>> {
    let mut q = sys_dept::Entity::find().filter(sys_dept::Column::DelFlag.eq("0"));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      q = q.filter(sys_dept::Column::TenantId.eq(tid));
    }
    let depts = q
      .order_by_asc(sys_dept::Column::OrderNum)
      .all(&state.db_admin)
      .await
      .db_err()?;

    let nodes: Vec<DeptSelectNode> = depts
      .into_iter()
      .map(|d| DeptSelectNode {
        id: d.dept_id,
        label: d.dept_name,
        parent_id: d.parent_id.unwrap_or(0),
      })
      .collect();

    Ok(build_tree(nodes))
  }

  // 查询除指定部门及其子部门外的列表（按租户隔离）
  pub async fn exclude_list(state: &AppState, dept_id: i64) -> AppResult<Vec<DeptListItem>> {
    let mut q = sys_dept::Entity::find().filter(sys_dept::Column::DelFlag.eq("0"));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      q = q.filter(sys_dept::Column::TenantId.eq(tid));
    }
    let all = q
      .order_by_asc(sys_dept::Column::ParentId)
      .order_by_asc(sys_dept::Column::OrderNum)
      .all(&state.db_admin)
      .await
      .db_err()?;

    // 递归收集 dept_id 及其所有子孙 ID
    let exclude_ids = Self::collect_descendant_ids(&all, dept_id);

    let result = all
      .into_iter()
      .filter(|d| !exclude_ids.contains(&d.dept_id))
      .map(DeptListItem::from_model)
      .collect();
    Ok(result)
  }

  // 查询角色的部门树 + 已勾选的部门 ID（按租户隔离）
  pub async fn role_dept_treeselect(
    state: &AppState,
    role_id: i64,
  ) -> AppResult<RoleDeptTreeselectData> {
    let mut dq = sys_dept::Entity::find().filter(sys_dept::Column::DelFlag.eq("0"));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      dq = dq.filter(sys_dept::Column::TenantId.eq(tid));
    }
    let dept_models = dq
      .order_by_asc(sys_dept::Column::OrderNum)
      .all(&state.db_admin)
      .await
      .db_err()?;
    let allowed_ids: HashSet<i64> = dept_models.iter().map(|d| d.dept_id).collect();
    let depts = build_tree(
      dept_models
        .into_iter()
        .map(|d| DeptSelectNode {
          id: d.dept_id,
          label: d.dept_name,
          parent_id: d.parent_id.unwrap_or(0),
        })
        .collect(),
    );

    // 查 sys_role_dept 获取角色已分配的部门 ID，且仅保留当前租户未删除的部门
    let role_depts = sys_role_dept::Entity::find()
      .filter(sys_role_dept::Column::RoleId.eq(role_id))
      .all(&state.db_admin)
      .await
      .db_err()?;
    let checked_keys: Vec<i64> = role_depts
      .into_iter()
      .map(|rd| rd.dept_id)
      .filter(|id| allowed_ids.contains(id))
      .collect();

    Ok(RoleDeptTreeselectData {
      depts,
      checked_keys,
    })
  }

  // 递归收集指定 ID 及其所有子孙 ID
  fn collect_descendant_ids(all: &[sys_dept::Model], root_id: i64) -> HashSet<i64> {
    let mut ids = HashSet::new();
    ids.insert(root_id);
    let mut queue = vec![root_id];
    while let Some(pid) = queue.pop() {
      for d in all {
        if d.parent_id == Some(pid) && !ids.contains(&d.dept_id) {
          ids.insert(d.dept_id);
          queue.push(d.dept_id);
        }
      }
    }
    ids
  }
}

#[cfg(test)]
mod tests {
  use super::*;

  #[test]
  fn rewrite_mpath_prefix_does_not_corrupt_suffix_matching_ids() {
    // 反例 2A: REPLACE("1.21.", "1.", "9.1.") = "9.1.29.1."（损坏），精确前缀替换必须得 "9.1.21."
    assert_eq!(rewrite_mpath_prefix("1.21.", "1.", "9.1."), "9.1.21.");
    assert_eq!(rewrite_mpath_prefix("1.11.101.", "1.", "9.1."), "9.1.11.101.");
    assert_eq!(rewrite_mpath_prefix("2.12.22.", "2.", "8.2."), "8.2.12.22.");
    // 不匹配前缀的节点保持原样
    assert_eq!(rewrite_mpath_prefix("21.1.", "1.", "9.1."), "21.1.");
  }

  #[test]
  fn cycle_detection_rejects_self_and_descendants_only() {
    assert!(has_cycle_mpath("1.", 1));
    assert!(has_cycle_mpath("1.21.31.", 1));
    assert!(has_cycle_mpath("1.21.31.", 21));
    assert!(!has_cycle_mpath("21.31.", 1));
    assert!(!has_cycle_mpath("9.", 1));
    assert!(!has_cycle_mpath("", 1));
  }
}
