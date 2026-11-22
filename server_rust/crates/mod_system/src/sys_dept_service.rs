use sea_orm::*;
use std::collections::HashSet;

use crate::entities::{sys_dept, sys_role_dept};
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

impl DeptService {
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
    let dept = sys_dept::ActiveModel {
      parent_id: Set(body.parent_id),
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

    sys_dept::Entity::insert(dept)
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  pub async fn update(state: &AppState, body: UpdateDeptBody, update_by: &str) -> AppResult<()> {
    let mut find = sys_dept::Entity::find_by_id(body.dept_id);
    if let Some(tid) = tenant_context::tenant_filter_id() {
      find = find.filter(sys_dept::Column::TenantId.eq(tid));
    }
    let dept = find
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("部门不存在".into()))?;

    let now = time_utils::now_utc();
    let mut active: sys_dept::ActiveModel = dept.into();
    if let Some(pid) = body.parent_id {
      active.parent_id = Set(Some(pid));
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
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);

    active.update(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn remove(state: &AppState, dept_id: i64) -> AppResult<()> {
    // 检查是否有子部门
    let child_count = sys_dept::Entity::find()
      .filter(sys_dept::Column::ParentId.eq(dept_id))
      .filter(sys_dept::Column::DelFlag.eq("0"))
      .count(&state.db_admin)
      .await
      .db_err()?;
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
    }
    Ok(())
  }

  // 查询部门下拉树（{id, label, children}）
  pub async fn treeselect(
    state: &AppState,
  ) -> AppResult<Vec<qadmin_core::tree::TreeNode<DeptSelectNode>>> {
    let depts = sys_dept::Entity::find()
      .filter(sys_dept::Column::DelFlag.eq("0"))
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

  // 查询除指定部门及其子部门外的列表
  pub async fn exclude_list(state: &AppState, dept_id: i64) -> AppResult<Vec<DeptListItem>> {
    let all = sys_dept::Entity::find()
      .filter(sys_dept::Column::DelFlag.eq("0"))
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

  // 查询角色的部门树 + 已勾选的部门 ID
  pub async fn role_dept_treeselect(
    state: &AppState,
    role_id: i64,
  ) -> AppResult<RoleDeptTreeselectData> {
    let depts = Self::treeselect(state).await?;

    // 查 sys_role_dept 获取角色已分配的部门 ID
    let role_depts = sys_role_dept::Entity::find()
      .filter(sys_role_dept::Column::RoleId.eq(role_id))
      .all(&state.db_admin)
      .await
      .db_err()?;
    let checked_keys: Vec<i64> = role_depts.iter().map(|rd| rd.dept_id).collect();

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
