use sea_orm::*;
use sea_orm::sea_query::Expr;
use std::collections::HashSet;

use crate::entities::{sys_menu, sys_role, sys_role_menu};
use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::time_utils;
use qadmin_core::tree::build_tree;
use qadmin_infra::app_state::AppState;

use crate::system_dto::{
  CreateMenuBody, MenuListQuery, MenuSelectNode, MenuTreeItem, RoleMenuTreeselectData,
  UpdateMenuBody,
};
use crate::sys_user_service::UserService;

pub struct MenuService;

impl MenuService {
  pub async fn list(state: &AppState, query: &MenuListQuery) -> AppResult<Vec<sys_menu::Model>> {
    let mut select = sys_menu::Entity::find();

    if let Some(ref name) = query.menu_name {
      select = select.filter(sys_menu::Column::MenuName.contains(name));
    }
    if let Some(ref status) = query.status {
      select = select.filter(sys_menu::Column::Status.eq(status));
    }
    if let Some(ref visible) = query.visible {
      select = select.filter(sys_menu::Column::Visible.eq(visible));
    }

    select
      .order_by_asc(sys_menu::Column::ParentId)
      .order_by_asc(sys_menu::Column::OrderNum)
      .all(&state.db_admin)
      .await
      .db_err()
  }

  pub async fn detail(state: &AppState, menu_id: i64) -> AppResult<sys_menu::Model> {
    sys_menu::Entity::find_by_id(menu_id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("菜单不存在".into()))
  }

  pub async fn add(state: &AppState, body: CreateMenuBody, create_by: &str) -> AppResult<()> {
    let now = time_utils::now_utc();
    let parent_mpath = if let Some(pid) = body.parent_id {
      if pid > 0 {
        let parent = sys_menu::Entity::find_by_id(pid)
          .one(&state.db_admin)
          .await
          .db_err()?
          .ok_or_else(|| AppError::NotFound("父菜单不存在".into()))?;
        parent.mpath
      } else {
        String::new()
      }
    } else {
      String::new()
    };

    // 归一化: 0/None => NULL（对齐 NestJS/Go，根菜单 parent_menu_id = NULL）
    let normalized_parent_id = body.parent_id.and_then(|pid| if pid > 0 { Some(pid) } else { None });
    let menu = sys_menu::ActiveModel {
      menu_name: Set(body.menu_name),
      parent_id: Set(normalized_parent_id),
      order_num: Set(body.order_num.unwrap_or(0)),
      path: Set(body.path.or(Some(String::new()))),
      component: Set(body.component),
      query: Set(body.query),
      is_frame: Set(body.is_frame.unwrap_or(1)),
      is_cache: Set(body.is_cache.map(|v| v.to_string()).unwrap_or_else(|| "0".to_string())),
      menu_type: Set(body.menu_type.unwrap_or_else(|| "M".to_string())),
      visible: Set(body.visible.unwrap_or_else(|| "0".to_string())),
      status: Set(body.status.unwrap_or_else(|| "0".to_string())),
      perms: Set(body.perms),
      icon: Set(body.icon.or(Some(String::new()))),
      mpath: Set(String::new()),
      create_by: Set(Some(create_by.to_string())),
      update_by: Set(Some(create_by.to_string())),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(body.remark.or(Some(String::new()))),
      ..Default::default()
    };

    let result = sys_menu::Entity::insert(menu)
      .exec(&state.db_admin)
      .await
      .db_err()?;
    let new_id = result.last_insert_id;
    let new_mpath = format!("{}{new_id}.", parent_mpath);
    sys_menu::Entity::update_many()
      .col_expr(sys_menu::Column::Mpath, Expr::value(&new_mpath))
      .filter(sys_menu::Column::MenuId.eq(new_id))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  pub async fn update(state: &AppState, body: UpdateMenuBody, update_by: &str) -> AppResult<()> {
    let menu_id = body.menu_id;
    let menu = sys_menu::Entity::find_by_id(body.menu_id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("菜单不存在".into()))?;

    let old_parent_id = menu.parent_id;
    let old_status = menu.status.clone();
    let old_perms = menu.perms.clone();
    let changed_parent_id = body.parent_id;
    let changed_status = body.status.clone();
    let changed_perms = body.perms.clone();
    let now = time_utils::now_utc();
    let effective_parent_id = changed_parent_id
      .map(|pid| if pid > 0 { pid } else { 0 })
      .unwrap_or(old_parent_id.unwrap_or(0));
    let parent_mpath = if effective_parent_id > 0 {
      let parent = sys_menu::Entity::find_by_id(effective_parent_id)
        .one(&state.db_admin)
        .await
        .db_err()?
        .ok_or_else(|| AppError::NotFound("父菜单不存在".into()))?;
      // 防循环：不能挂到自身或子孙下面（对齐 Go/NestJS）
      if format!(".{}", parent.mpath).contains(&format!(".{}.", menu_id)) {
        return Err(AppError::BadRequest("不能将菜单挂载到自身或其子菜单下".into()));
      }
      parent.mpath
    } else {
      String::new()
    };
    let old_mpath_val = menu.mpath.clone();
    let new_mpath = format!("{}{menu_id}.", parent_mpath);

    let txn = state.db_admin.begin().await.db_err()?;
    let mut active: sys_menu::ActiveModel = menu.into();
    if let Some(name) = body.menu_name {
      active.menu_name = Set(name);
    }
    if let Some(parent_id) = body.parent_id {
      active.parent_id = Set(if parent_id > 0 { Some(parent_id) } else { None });
    }
    if let Some(num) = body.order_num {
      active.order_num = Set(num);
    }
    if body.path.is_some() {
      active.path = Set(body.path);
    }
    if body.component.is_some() {
      active.component = Set(body.component);
    }
    if body.query.is_some() {
      active.query = Set(body.query);
    }
    if let Some(v) = body.is_frame {
      active.is_frame = Set(v);
    }
    if let Some(v) = body.is_cache {
      active.is_cache = Set(v.to_string());
    }
    if let Some(mt) = body.menu_type {
      active.menu_type = Set(mt);
    }
    if let Some(visible) = body.visible {
      active.visible = Set(visible);
    }
    if let Some(status) = body.status {
      active.status = Set(status);
    }
    if body.perms.is_some() {
      active.perms = Set(body.perms);
    }
    if body.icon.is_some() {
      active.icon = Set(body.icon);
    }
    if body.remark.is_some() {
      active.remark = Set(body.remark);
    }
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);

    active.update(&txn).await.db_err()?;

    if old_mpath_val != new_mpath {
      use sea_orm::{ConnectionTrait, DatabaseBackend, Statement};
      txn.execute_raw(Statement::from_sql_and_values(
        DatabaseBackend::MySql,
        "UPDATE sys_menu SET mpath = ? WHERE menu_id = ?",
        [new_mpath.clone().into(), menu_id.into()],
      )).await.db_err()?;
      if !old_mpath_val.is_empty() {
        // 精确前缀替换（禁止 REPLACE 全局子串替换，防 1.21. 被误改为 9.1.29.1.）
        txn.execute_raw(Statement::from_sql_and_values(
          DatabaseBackend::MySql,
          "UPDATE sys_menu SET mpath = CONCAT(?, SUBSTRING(mpath, CHAR_LENGTH(?) + 1)) WHERE mpath LIKE ? AND menu_id != ?",
          [new_mpath.into(), old_mpath_val.clone().into(), format!("{}%", old_mpath_val).into(), menu_id.into()],
        )).await.db_err()?;
      }
    }
    txn.commit().await.db_err()?;

    if changed_parent_id.is_some() || changed_status.is_some() || changed_perms.is_some() {
      let parent_changed = changed_parent_id.as_ref().is_some_and(|parent_id| {
        let new_parent_id = if *parent_id == 0 { None } else { Some(*parent_id) };
        old_parent_id != new_parent_id
      });
      let status_changed = changed_status
        .as_ref()
        .is_some_and(|status| status != &old_status);
      let perms_changed = changed_perms
        .as_ref()
        .is_some_and(|perms| old_perms.as_ref() != Some(perms));
      let user_ids = if parent_changed || status_changed {
        Self::find_affected_user_ids_by_menu_subtree(state, menu_id).await?
      } else if perms_changed {
        Self::find_affected_user_ids_by_menu_id(state, menu_id).await?
      } else {
        vec![]
      };
      for user_id in user_ids {
        UserService::clear_all_user_cache(state, user_id).await?;
      }
    }
    Ok(())
  }

  pub async fn remove(state: &AppState, menu_id: i64) -> AppResult<()> {
    // 检查是否有子菜单
    let child_count = sys_menu::Entity::find()
      .filter(sys_menu::Column::ParentId.eq(menu_id))
      .count(&state.db_admin)
      .await
      .db_err()?;
    if child_count > 0 {
      return Err(AppError::BadRequest("存在子菜单，不允许删除".into()));
    }

    let user_ids = Self::find_affected_user_ids_by_menu_id(state, menu_id).await?;

    sys_role_menu::Entity::delete_many()
      .filter(sys_role_menu::Column::MenuId.eq(menu_id))
      .exec(&state.db_admin)
      .await
      .db_err()?;

    sys_menu::Entity::delete_by_id(menu_id)
      .exec(&state.db_admin)
      .await
      .db_err()?;
    for user_id in user_ids {
      UserService::clear_all_user_cache(state, user_id).await?;
    }
    Ok(())
  }

  pub fn to_tree_items(menus: Vec<sys_menu::Model>) -> Vec<MenuTreeItem> {
    menus
      .into_iter()
      .map(|m| MenuTreeItem {
        menu_id: m.menu_id,
        menu_name: m.menu_name,
        parent_id: m.parent_id.unwrap_or(0),
        order_num: m.order_num,
        path: m.path,
        component: m.component,
        query: m.query,
        is_frame: Some(m.is_frame),
        is_cache: m.is_cache.parse::<i32>().ok(),
        menu_type: m.menu_type,
        visible: m.visible,
        status: m.status,
        perms: m.perms,
        icon: m.icon,
        create_time: m.create_time,
      })
      .collect()
  }

  // 查询菜单下拉树（{id, label, children}）
  pub async fn treeselect(
    state: &AppState,
  ) -> AppResult<Vec<qadmin_core::tree::TreeNode<MenuSelectNode>>> {
    let menus = sys_menu::Entity::find()
      .order_by_asc(sys_menu::Column::OrderNum)
      .all(&state.db_admin)
      .await
      .db_err()?;

    let nodes: Vec<MenuSelectNode> = menus
      .into_iter()
      .map(|m| MenuSelectNode {
        id: m.menu_id,
        label: m.menu_name,
        parent_id: m.parent_id.unwrap_or(0),
      })
      .collect();

    Ok(build_tree(nodes))
  }

  // 查询除指定菜单及其子菜单外的列表
  // NestJS 用 mpath 排除，Rust entity 无 mpath，改用内存递归收集子 ID
  pub async fn exclude_list(state: &AppState, menu_id: i64) -> AppResult<Vec<sys_menu::Model>> {
    let all = sys_menu::Entity::find()
      .order_by_asc(sys_menu::Column::ParentId)
      .order_by_asc(sys_menu::Column::OrderNum)
      .all(&state.db_admin)
      .await
      .db_err()?;

    // 递归收集 menu_id 及其所有子孙 ID
    let exclude_ids = Self::collect_descendant_ids(&all, menu_id);

    let result = all
      .into_iter()
      .filter(|m| !exclude_ids.contains(&m.menu_id))
      .collect();
    Ok(result)
  }

  // 查询角色的菜单树 + 已勾选的菜单 ID
  pub async fn role_menu_treeselect(
    state: &AppState,
    role_id: i64,
  ) -> AppResult<RoleMenuTreeselectData> {
    let menus = Self::treeselect(state).await?;

    // 查 sys_role_menu 获取角色已分配的菜单 ID
    let role_menus = sys_role_menu::Entity::find()
      .filter(sys_role_menu::Column::RoleId.eq(role_id))
      .all(&state.db_admin)
      .await
      .db_err()?;
    let mut checked_keys: Vec<i64> = role_menus.iter().map(|rm| rm.menu_id).collect();

    // 查角色的 menu_check_strictly（父子联动）
    // 父子联动时只保留叶子节点（排除作为祖先的 ID）
    let role = sys_role::Entity::find_by_id(role_id)
      .one(&state.db_admin)
      .await
      .db_err()?;
    if let Some(role) = role {
      if role.menu_check_strictly.unwrap_or(false) {
        // 查所有菜单构建父子关系，过滤掉作为别人祖先的 ID
        let all_menus = sys_menu::Entity::find()
          .all(&state.db_admin)
          .await
          .db_err()?;
        let checked_set: HashSet<i64> = checked_keys.iter().copied().collect();
        // 如果某个 checked id 是另一个 checked id 的祖先，移除它
        checked_keys = checked_keys
          .into_iter()
          .filter(|&id| {
            !all_menus.iter().any(|m| {
              m.menu_id != id
                && checked_set.contains(&m.menu_id)
                && Self::is_ancestor_of(&all_menus, id, m.menu_id)
            })
          })
          .collect();
      }
    }

    Ok(RoleMenuTreeselectData {
      menus,
      checked_keys,
    })
  }

  // 递归收集指定 ID 及其所有子孙 ID
  fn collect_descendant_ids(all: &[sys_menu::Model], root_id: i64) -> HashSet<i64> {
    let mut ids = HashSet::new();
    ids.insert(root_id);
    let mut queue = vec![root_id];
    while let Some(pid) = queue.pop() {
      for m in all {
        if m.parent_id.unwrap_or(0) == pid && !ids.contains(&m.menu_id) {
          ids.insert(m.menu_id);
          queue.push(m.menu_id);
        }
      }
    }
    ids
  }

  // 判断 ancestor_id 是否是 descendant_id 的祖先
  fn is_ancestor_of(all: &[sys_menu::Model], ancestor_id: i64, descendant_id: i64) -> bool {
    let mut current = descendant_id;
    loop {
      let parent = all.iter().find(|m| m.menu_id == current);
      match parent {
        Some(m) if m.parent_id.unwrap_or(0) == 0 => return false,
        Some(m) if m.parent_id.unwrap_or(0) == ancestor_id => return true,
        Some(m) => current = m.parent_id.unwrap_or(0),
        None => return false,
      }
    }
  }

  async fn find_affected_user_ids_by_menu_id(
    state: &AppState,
    menu_id: i64,
  ) -> AppResult<Vec<i64>> {
    use sea_orm::{ConnectionTrait, DatabaseBackend, Statement};

    let rows = state
      .db_admin
      .query_all_raw(Statement::from_sql_and_values(
        DatabaseBackend::MySql,
      "SELECT DISTINCT ur.user_id FROM sys_role_menu rm \
         INNER JOIN sys_user_role ur ON ur.role_id = rm.role_id \
         INNER JOIN sys_user u ON u.user_id = ur.user_id \
         WHERE rm.menu_id = ? AND u.del_flag = '0'",
        [sea_orm::Value::BigInt(Some(menu_id))],
      ))
      .await
      .db_err()?;
    Ok(rows
      .iter()
      .filter_map(|row| row.try_get::<i64>("", "user_id").ok())
      .collect())
  }

  async fn find_affected_user_ids_by_menu_subtree(
    state: &AppState,
    menu_id: i64,
  ) -> AppResult<Vec<i64>> {
    let all = sys_menu::Entity::find()
      .all(&state.db_admin)
      .await
      .db_err()?;
    let menu_ids: Vec<i64> = Self::collect_descendant_ids(&all, menu_id)
      .into_iter()
      .collect();
    if menu_ids.is_empty() {
      return Ok(vec![]);
    }

    use sea_orm::{ConnectionTrait, DatabaseBackend, Statement};
    let placeholders = menu_ids.iter().map(|_| "?").collect::<Vec<_>>().join(",");
    let rows = state
      .db_admin
      .query_all_raw(Statement::from_sql_and_values(
        DatabaseBackend::MySql,
        &format!(
          "SELECT DISTINCT ur.user_id FROM sys_role_menu rm \
           INNER JOIN sys_user_role ur ON ur.role_id = rm.role_id \
           INNER JOIN sys_user u ON u.user_id = ur.user_id \
           WHERE rm.menu_id IN ({placeholders}) AND u.del_flag = '0'"
        ),
        menu_ids
          .iter()
          .map(|id| sea_orm::Value::BigInt(Some(*id)))
          .collect::<Vec<_>>(),
      ))
      .await
      .db_err()?;
    Ok(rows
      .iter()
      .filter_map(|row| row.try_get::<i64>("", "user_id").ok())
      .collect())
  }
}
