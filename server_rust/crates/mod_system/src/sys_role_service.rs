use std::collections::HashSet;

use sea_orm::*;

use crate::entities::{sys_role, sys_role_dept, sys_role_menu, sys_user, sys_user_role};
use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::response::PageData;
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;
use qadmin_mod_base_tenant::tenant_context;

use crate::system_dto::{
  AllocatedListQuery, AllocatedUserItem, RoleChangeStatusBody, CreateRoleBody, DataScopeBody,
  RoleListQuery, UpdateRoleBody,
};
use crate::sys_user_service::UserService;

pub struct RoleService;

impl RoleService {
  fn apply_filters(
    mut select: Select<sys_role::Entity>,
    query: &RoleListQuery,
  ) -> Select<sys_role::Entity> {
    // 租户隔离（对齐 NestJS tenantWhere）
    if let Some(tid) = tenant_context::tenant_filter_id() {
      select = select.filter(sys_role::Column::TenantId.eq(tid));
    }
    if let Some(ref name) = query.role_name {
      select = select.filter(sys_role::Column::RoleName.contains(name));
    }
    if let Some(ref key) = query.role_key {
      select = select.filter(sys_role::Column::RoleKey.contains(key));
    }
    if let Some(ref status) = query.status {
      select = select.filter(sys_role::Column::Status.eq(status));
    }
    if let Some(ref params) = query.params {
      if let Some(begin) = &params.begin_time {
        if let Some(b) = qadmin_core::time_utils::biz_begin_to_utc(begin) {
          select = select.filter(sys_role::Column::CreateTime.gte(b));
        }
      }
      if let Some(end) = &params.end_time {
        if let Some(e) = qadmin_core::time_utils::biz_end_exclusive_to_utc(end) {
          select = select.filter(sys_role::Column::CreateTime.lt(e));
        }
      }
    }
    select
  }

  pub async fn list(
    state: &AppState,
    query: &RoleListQuery,
  ) -> AppResult<PageData<sys_role::Model>> {
    let select = Self::apply_filters(
      sys_role::Entity::find().filter(sys_role::Column::DelFlag.eq("0")),
      query,
    );

    let total = select.clone().count(&state.db_admin).await.db_err()?;
    let rows = select
      .order_by_asc(sys_role::Column::RoleSort)
      .offset(Some(query.pagination.offset()))
      .limit(Some(query.pagination.limit()))
      .all(&state.db_admin)
      .await
      .db_err()?;

    Ok(PageData::new(rows, total))
  }

  pub async fn list_all(
    state: &AppState,
    query: &RoleListQuery,
  ) -> AppResult<Vec<sys_role::Model>> {
    let select = Self::apply_filters(
      sys_role::Entity::find().filter(sys_role::Column::DelFlag.eq("0")),
      query,
    );
    select
      .order_by_asc(sys_role::Column::RoleSort)
      .all(&state.db_admin)
      .await
      .db_err()
  }

  pub async fn detail(state: &AppState, role_id: i64) -> AppResult<sys_role::Model> {
    let mut q = sys_role::Entity::find_by_id(role_id);
    if let Some(tid) = tenant_context::tenant_filter_id() {
      q = q.filter(sys_role::Column::TenantId.eq(tid));
    }
    q.one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("角色不存在".into()))
  }

  // 校验所选菜单 ⊆ 当前租户套餐菜单，防越套餐提权（对齐 NestJS assertMenusInTenantPackage）
  async fn assert_menus_in_tenant_package(state: &AppState, menu_ids: &[i64]) -> AppResult<()> {
    if tenant_context::is_ignore() || !tenant_context::is_enabled() {
      return Ok(());
    }
    let tid = match tenant_context::get_tenant_id() {
      Some(t) if t != 0 => t,
      _ => return Ok(()),
    };
    let allowed =
      qadmin_mod_base_tenant::tenant_service::TenantService::get_tenant_allowed_menu_ids(state, tid)
        .await?;
    let Some(allowed) = allowed else {
      return Ok(());
    };
    let allowed_set: std::collections::HashSet<i64> =
      allowed.into_iter().map(|x| x as i64).collect();
    if menu_ids.iter().any(|id| !allowed_set.contains(id)) {
      return Err(AppError::BadRequest("所选菜单超出当前租户套餐范围".into()));
    }
    Ok(())
  }

  fn is_reserved_admin_role_key(role_key: &str) -> bool {
    role_key.trim().eq_ignore_ascii_case("admin")
  }

  fn is_super_admin_operator(operator: &CurrentUser) -> bool {
    operator.user_id == 1
      && operator.tenant_id == tenant_context::SYSTEM_TENANT_ID
      && tenant_context::tenant_for_insert() == tenant_context::SYSTEM_TENANT_ID
  }

  async fn ensure_role_in_tenant(state: &AppState, role_id: i64) -> AppResult<sys_role::Model> {
    let mut find = sys_role::Entity::find_by_id(role_id)
      .filter(sys_role::Column::DelFlag.eq("0"));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      find = find.filter(sys_role::Column::TenantId.eq(tid));
    }
    find
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("角色不存在或不属于当前租户".into()))
  }

  async fn validate_users_in_tenant(state: &AppState, user_ids: &[i64]) -> AppResult<Vec<i64>> {
    let mut unique_user_ids = Vec::with_capacity(user_ids.len());
    let mut seen = HashSet::with_capacity(user_ids.len());
    for &user_id in user_ids {
      if user_id > 0 && seen.insert(user_id) {
        unique_user_ids.push(user_id);
      }
    }
    if unique_user_ids.is_empty() {
      return Ok(unique_user_ids);
    }
    let mut user_q = sys_user::Entity::find()
      .filter(sys_user::Column::UserId.is_in(unique_user_ids.clone()))
      .filter(sys_user::Column::DelFlag.eq("0"));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      user_q = user_q.filter(sys_user::Column::TenantId.eq(tid));
    }
    let existing_count = user_q.count(&state.db_admin).await.db_err()?;
    if existing_count != unique_user_ids.len() as u64 {
      return Err(AppError::BadRequest("存在无效或不属于当前租户的用户".into()));
    }
    Ok(unique_user_ids)
  }

  pub async fn add(
    state: &AppState,
    body: CreateRoleBody,
    operator: &CurrentUser,
    create_by: &str,
  ) -> AppResult<()> {
    if Self::is_reserved_admin_role_key(&body.role_key) && !Self::is_super_admin_operator(operator) {
      return Err(AppError::BadRequest("非超级管理员禁止设置权限字符 admin".into()));
    }
    Self::assert_menus_in_tenant_package(state, body.menu_ids.as_deref().unwrap_or(&[])).await?;
    // 检查角色名唯一（按租户）
    let mut uniq = sys_role::Entity::find()
      .filter(sys_role::Column::RoleName.eq(&body.role_name))
      .filter(sys_role::Column::DelFlag.eq("0"));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      uniq = uniq.filter(sys_role::Column::TenantId.eq(tid));
    }
    let exists = uniq.one(&state.db_admin).await.db_err()?;
    if exists.is_some() {
      return Err(AppError::BadRequest(format!(
        "角色名称 {} 已存在",
        body.role_name
      )));
    }
    // 检查角色权限字符唯一（按租户）
    let mut key_uniq = sys_role::Entity::find()
      .filter(sys_role::Column::RoleKey.eq(&body.role_key))
      .filter(sys_role::Column::DelFlag.eq("0"));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      key_uniq = key_uniq.filter(sys_role::Column::TenantId.eq(tid));
    }
    if key_uniq.one(&state.db_admin).await.db_err()?.is_some() {
      return Err(AppError::BadRequest("角色权限字符已存在".into()));
    }

    let now = time_utils::now_utc();
    let role = sys_role::ActiveModel {
      role_name: Set(body.role_name),
      role_key: Set(body.role_key),
      role_sort: Set(body.role_sort.unwrap_or(0)),
      data_scope: Set(body.data_scope.unwrap_or_else(|| "1".to_string())),
      menu_check_strictly: Set(body.menu_check_strictly),
      dept_check_strictly: Set(body.dept_check_strictly),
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

    let result = sys_role::Entity::insert(role)
      .exec(&state.db_admin)
      .await
      .db_err()?;
    let new_role_id = result.last_insert_id;

    // 关联菜单
    if let Some(menu_ids) = body.menu_ids {
      for menu_id in menu_ids {
        let rm = sys_role_menu::ActiveModel {
          role_id: Set(new_role_id),
          menu_id: Set(menu_id),
        };
        sys_role_menu::Entity::insert(rm)
          .exec(&state.db_admin)
          .await
          .db_err()?;
      }
    }

    Ok(())
  }

  pub async fn update(
    state: &AppState,
    body: UpdateRoleBody,
    operator: &CurrentUser,
    update_by: &str,
  ) -> AppResult<()> {
    let role = Self::ensure_role_in_tenant(state, body.role_id).await?;

    // 不允许修改 admin 角色
    if role.role_key == "admin" || role.role_id == 1 {
      return Err(AppError::BadRequest("不允许修改超级管理员角色".into()));
    }
    if let Some(ref key) = body.role_key {
      if Self::is_reserved_admin_role_key(key) && !Self::is_super_admin_operator(operator) {
        return Err(AppError::BadRequest("非超级管理员禁止设置权限字符 admin".into()));
      }
      let mut key_uniq = sys_role::Entity::find()
        .filter(sys_role::Column::RoleKey.eq(key))
        .filter(sys_role::Column::DelFlag.eq("0"))
        .filter(sys_role::Column::RoleId.ne(body.role_id));
      if let Some(tid) = tenant_context::tenant_filter_id() {
        key_uniq = key_uniq.filter(sys_role::Column::TenantId.eq(tid));
      }
      if key_uniq.one(&state.db_admin).await.db_err()?.is_some() {
        return Err(AppError::BadRequest("角色权限字符已存在".into()));
      }
    }

    Self::assert_menus_in_tenant_package(state, body.menu_ids.as_deref().unwrap_or(&[])).await?;

    let now = time_utils::now_utc();
    let mut active: sys_role::ActiveModel = role.into();
    if let Some(name) = body.role_name {
      active.role_name = Set(name);
    }
    if let Some(key) = body.role_key {
      active.role_key = Set(key);
    }
    if let Some(sort) = body.role_sort {
      active.role_sort = Set(sort);
    }
    if let Some(scope) = body.data_scope {
      active.data_scope = Set(scope);
    }
    if let Some(status) = body.status {
      active.status = Set(status);
    }
    if let Some(remark) = body.remark {
      active.remark = Set(Some(remark));
    }
    if body.menu_check_strictly.is_some() {
      active.menu_check_strictly = Set(body.menu_check_strictly);
    }
    if body.dept_check_strictly.is_some() {
      active.dept_check_strictly = Set(body.dept_check_strictly);
    }
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);

    active.update(&state.db_admin).await.db_err()?;

    // 重建菜单关联
    if let Some(menu_ids) = body.menu_ids {
      sys_role_menu::Entity::delete_many()
        .filter(sys_role_menu::Column::RoleId.eq(body.role_id))
        .exec(&state.db_admin)
        .await
        .db_err()?;
      for menu_id in menu_ids {
        let rm = sys_role_menu::ActiveModel {
          role_id: Set(body.role_id),
          menu_id: Set(menu_id),
        };
        sys_role_menu::Entity::insert(rm)
          .exec(&state.db_admin)
          .await
          .db_err()?;
      }
    }

    Self::clear_affected_user_cache(state, body.role_id).await?;
    Ok(())
  }

  pub async fn remove(state: &AppState, role_ids: Vec<i64>) -> AppResult<()> {
    let now = time_utils::now_utc();
    for role_id in &role_ids {
      if *role_id == 1 {
        return Err(AppError::BadRequest("不允许删除超级管理员角色".into()));
      }
    }
    let affected_user_ids = Self::find_user_ids_by_role_ids(state, &role_ids).await?;
    for role_id in &role_ids {
      let mut find = sys_role::Entity::find_by_id(*role_id);
      if let Some(tid) = tenant_context::tenant_filter_id() {
        find = find.filter(sys_role::Column::TenantId.eq(tid));
      }
      let role = find.one(&state.db_admin).await.db_err()?;
      if let Some(r) = role {
        let mut active: sys_role::ActiveModel = r.into();
        active.del_flag = Set("2".to_string());
        active.update_time = Set(now);
        active.update(&state.db_admin).await.db_err()?;
      }
    }
    for user_id in affected_user_ids {
      UserService::clear_all_user_cache(state, user_id).await?;
    }
    Ok(())
  }

  // 分配数据权限
  pub async fn update_data_scope(
    state: &AppState,
    body: DataScopeBody,
    update_by: &str,
  ) -> AppResult<()> {
    let mut find = sys_role::Entity::find_by_id(body.role_id);
    if let Some(tid) = tenant_context::tenant_filter_id() {
      find = find.filter(sys_role::Column::TenantId.eq(tid));
    }
    let role = find
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("角色不存在".into()))?;

    if role.role_key == "admin" {
      return Err(AppError::BadRequest("不允许修改超级管理员角色".into()));
    }

    let now = time_utils::now_utc();
    let mut active: sys_role::ActiveModel = role.into();
    active.data_scope = Set(body.data_scope);
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);
    active.update(&state.db_admin).await.db_err()?;

    // 重建 sys_role_dept 关联
    sys_role_dept::Entity::delete_many()
      .filter(sys_role_dept::Column::RoleId.eq(body.role_id))
      .exec(&state.db_admin)
      .await
      .db_err()?;

    if let Some(dept_ids) = body.dept_ids {
      for dept_id in dept_ids {
        let rd = sys_role_dept::ActiveModel {
          role_id: Set(body.role_id),
          dept_id: Set(dept_id),
        };
        sys_role_dept::Entity::insert(rd)
          .exec(&state.db_admin)
          .await
          .db_err()?;
      }
    }

    Self::clear_affected_user_cache(state, body.role_id).await?;
    Ok(())
  }

  // 更改角色状态
  pub async fn change_status(
    state: &AppState,
    body: RoleChangeStatusBody,
    update_by: &str,
  ) -> AppResult<()> {
    let role = Self::ensure_role_in_tenant(state, body.role_id).await?;

    if role.role_key == "admin" || role.role_id == 1 {
      return Err(AppError::BadRequest("不允许修改超级管理员角色".into()));
    }

    let now = time_utils::now_utc();
    let mut active: sys_role::ActiveModel = role.into();
    active.status = Set(body.status);
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);
    active.update(&state.db_admin).await.db_err()?;
    Self::clear_affected_user_cache(state, body.role_id).await?;

    Ok(())
  }

  // 查询角色下已分配的用户列表
  pub async fn allocated_list(
    state: &AppState,
    query: &AllocatedListQuery,
  ) -> AppResult<PageData<AllocatedUserItem>> {
    Self::ensure_role_in_tenant(state, query.role_id).await?;

    // 先查 sys_user_role 获取该角色下的 user_id 列表
    let user_role_list = sys_user_role::Entity::find()
      .filter(sys_user_role::Column::RoleId.eq(query.role_id))
      .all(&state.db_admin)
      .await
      .db_err()?;

    let user_ids: Vec<i64> = user_role_list.into_iter().map(|ur| ur.user_id).collect();
    if user_ids.is_empty() {
      return Ok(PageData::new(vec![], 0));
    }

    // 查询这些用户，附加租户隔离与筛选条件
    let mut select = sys_user::Entity::find()
      .filter(sys_user::Column::DelFlag.eq("0"))
      .filter(sys_user::Column::UserId.is_in(user_ids));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      select = select.filter(sys_user::Column::TenantId.eq(tid));
    }

    if let Some(ref name) = query.user_name {
      select = select.filter(sys_user::Column::UserName.contains(name));
    }
    if let Some(ref phone) = query.phonenumber {
      select = select.filter(sys_user::Column::Phonenumber.contains(phone));
    }

    let total = select.clone().count(&state.db_admin).await.db_err()?;
    let rows = select
      .order_by_asc(sys_user::Column::UserId)
      .offset(Some(query.pagination.offset()))
      .limit(Some(query.pagination.limit()))
      .all(&state.db_admin)
      .await
      .db_err()?;

    let items = rows
      .into_iter()
      .map(|u| AllocatedUserItem {
        user_id: u.user_id,
        user_name: u.user_name,
        nick_name: u.nick_name,
        email: u.email,
        phonenumber: u.phonenumber,
        status: u.status,
        create_time: u.create_time,
      })
      .collect();

    Ok(PageData::new(items, total))
  }

  // 查询角色下未分配的用户列表
  pub async fn unallocated_list(
    state: &AppState,
    query: &AllocatedListQuery,
  ) -> AppResult<PageData<AllocatedUserItem>> {
    Self::ensure_role_in_tenant(state, query.role_id).await?;

    // 先查 sys_user_role 获取该角色下已有的 user_id
    let user_role_list = sys_user_role::Entity::find()
      .filter(sys_user_role::Column::RoleId.eq(query.role_id))
      .all(&state.db_admin)
      .await
      .db_err()?;

    let allocated_ids: Vec<i64> = user_role_list.into_iter().map(|ur| ur.user_id).collect();

    // 查询不在已分配列表中的用户（附加租户隔离）
    let mut select = sys_user::Entity::find()
      .filter(sys_user::Column::DelFlag.eq("0"))
      .filter(sys_user::Column::Status.eq("0"));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      select = select.filter(sys_user::Column::TenantId.eq(tid));
    }

    if !allocated_ids.is_empty() {
      select = select.filter(sys_user::Column::UserId.is_not_in(allocated_ids));
    }

    if let Some(ref name) = query.user_name {
      select = select.filter(sys_user::Column::UserName.contains(name));
    }
    if let Some(ref phone) = query.phonenumber {
      select = select.filter(sys_user::Column::Phonenumber.contains(phone));
    }

    let total = select.clone().count(&state.db_admin).await.db_err()?;
    let rows = select
      .order_by_asc(sys_user::Column::UserId)
      .offset(Some(query.pagination.offset()))
      .limit(Some(query.pagination.limit()))
      .all(&state.db_admin)
      .await
      .db_err()?;

    let items = rows
      .into_iter()
      .map(|u| AllocatedUserItem {
        user_id: u.user_id,
        user_name: u.user_name,
        nick_name: u.nick_name,
        email: u.email,
        phonenumber: u.phonenumber,
        status: u.status,
        create_time: u.create_time,
      })
      .collect();

    Ok(PageData::new(items, total))
  }

  // 取消角色下的用户（单个或批量）
  pub async fn cancel_auth_users(
    state: &AppState,
    role_id: i64,
    user_ids: Vec<i64>,
  ) -> AppResult<()> {
    let role = Self::ensure_role_in_tenant(state, role_id).await?;
    // 超管角色成员受保护，不允许经授权接口增删（防绕过角色锚点保护 #21/#24）
    if role.role_key == "admin" || role.role_id == 1 {
      return Err(AppError::BadRequest("超级管理员角色成员受保护，不允许变更".into()));
    }
    let unique_user_ids = Self::validate_users_in_tenant(state, &user_ids).await?;
    if unique_user_ids.is_empty() {
      return Ok(());
    }

    sys_user_role::Entity::delete_many()
      .filter(sys_user_role::Column::RoleId.eq(role_id))
      .filter(sys_user_role::Column::UserId.is_in(unique_user_ids.clone()))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    for user_id in unique_user_ids {
      UserService::clear_all_user_cache(state, user_id).await?;
    }

    Ok(())
  }

  // 给角色批量分配用户
  pub async fn select_all_auth_users(
    state: &AppState,
    role_id: i64,
    user_ids: Vec<i64>,
  ) -> AppResult<()> {
    let role = Self::ensure_role_in_tenant(state, role_id).await?;
    // 超管角色成员受保护，不允许经授权接口增删（防绕过角色锚点保护 #21/#24）
    if role.role_key == "admin" || role.role_id == 1 {
      return Err(AppError::BadRequest("超级管理员角色成员受保护，不允许变更".into()));
    }

    let unique_user_ids = Self::validate_users_in_tenant(state, &user_ids).await?;
    if unique_user_ids.is_empty() {
      return Ok(());
    }
    for user_id in &unique_user_ids {
      let ur = sys_user_role::ActiveModel {
        user_id: Set(*user_id),
        role_id: Set(role_id),
      };
      // INSERT IGNORE: 已存在则跳过（对齐 Go INSERT IGNORE + NestJS save 行为）
      // MySQL 没有 ON CONFLICT 语法，SeaORM on_conflict 对 MySQL 生成 ON DUPLICATE KEY UPDATE
      // 但双列复合主键时可能不生效，直接忽略 duplicate key 错误更可靠
      let result = sys_user_role::Entity::insert(ur)
        .exec(&state.db_admin)
        .await;
      if let Err(ref e) = result {
        let err_str = e.to_string();
        // MySQL duplicate key error code 1062
        if !err_str.contains("1062") && !err_str.contains("Duplicate entry") {
          result.db_err()?;
        }
      }
    }
    for user_id in unique_user_ids {
      UserService::clear_all_user_cache(state, user_id).await?;
    }

    Ok(())
  }

  async fn clear_affected_user_cache(state: &AppState, role_id: i64) -> AppResult<()> {
    let user_ids = Self::find_user_ids_by_role_ids(state, &[role_id]).await?;
    for user_id in user_ids {
      UserService::clear_all_user_cache(state, user_id).await?;
    }
    Ok(())
  }

  async fn find_user_ids_by_role_ids(
    state: &AppState,
    role_ids: &[i64],
  ) -> AppResult<Vec<i64>> {
    if role_ids.is_empty() {
      return Ok(vec![]);
    }
    use sea_orm::{ConnectionTrait, DatabaseBackend, Statement};
    let placeholders = role_ids.iter().map(|_| "?").collect::<Vec<_>>().join(",");
    let rows = state
      .db_admin
      .query_all_raw(Statement::from_sql_and_values(
        DatabaseBackend::MySql,
        &format!(
          "SELECT DISTINCT ur.user_id FROM sys_user_role ur \
           INNER JOIN sys_user u ON u.user_id = ur.user_id \
           WHERE ur.role_id IN ({placeholders}) AND u.del_flag = '0'"
        ),
        role_ids
          .iter()
          .map(|role_id| sea_orm::Value::BigInt(Some(*role_id)))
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
