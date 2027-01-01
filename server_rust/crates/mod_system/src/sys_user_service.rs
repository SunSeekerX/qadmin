use std::collections::{HashMap, HashSet, VecDeque};

use fred::prelude::*;
use sea_orm::*;
use sea_orm::prelude::Expr;

use crate::entities::{sys_dept, sys_post, sys_role, sys_user, sys_user_post, sys_user_role};
use qadmin_core::crypto::{check_bcrypt_async, hash_bcrypt_async};
use qadmin_core::error::{AppError, AppResult, IntoCacheError, IntoDatabaseError};
use qadmin_core::redis_keys;
use qadmin_core::response::PageData;
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;
use qadmin_mod_base_tenant::tenant_context;

use crate::system_dto::{
  AuthRoleResult, CreateUserBody, PostAndRoleResult, ProfileResult, UpdateProfileBody,
  UpdateSelfPwdBody, UpdateUserBody, UserDetailResult, UserListQuery,
};

pub struct UserService;

#[derive(Debug, serde::Serialize)]
#[serde(rename_all = "camelCase")]
pub struct UserListItem {
  #[serde(flatten)]
  pub user: sys_user::Model,
  pub dept: Option<sys_dept::Model>,
}

impl UserService {
  pub async fn list(
    state: &AppState,
    query: &UserListQuery,
    data_scope: Option<&str>,
  ) -> AppResult<PageData<UserListItem>> {
    if let Some(scope_sql) = data_scope {
      return Self::list_with_data_scope(state, query, scope_sql).await;
    }

    let mut select = sys_user::Entity::find().filter(sys_user::Column::DelFlag.eq("0"));
    // 租户隔离（对齐 NestJS tenantWhere）
    if let Some(tid) = tenant_context::tenant_filter_id() {
      select = select.filter(sys_user::Column::TenantId.eq(tid));
    }

    if let Some(ref name) = query.user_name {
      select = select.filter(sys_user::Column::UserName.contains(name));
    }
    if let Some(ref nick) = query.nick_name {
      select = select.filter(sys_user::Column::NickName.contains(nick));
    }
    if let Some(ref status) = query.status {
      select = select.filter(sys_user::Column::Status.eq(status));
    }
    if let Some(ref phone) = query.phonenumber {
      select = select.filter(sys_user::Column::Phonenumber.contains(phone));
    }
    if let Some(dept_id) = query.dept_id {
      select = select.filter(sys_user::Column::DeptId.is_in(Self::dept_filter_ids(state, dept_id).await?));
    }
    if let Some(ref params) = query.params {
      if let Some(begin) = &params.begin_time {
        if let Some(b) = qadmin_core::time_utils::biz_begin_to_utc(begin) {
          select = select.filter(sys_user::Column::CreateTime.gte(b));
        }
      }
      if let Some(end) = &params.end_time {
        if let Some(e) = qadmin_core::time_utils::biz_end_exclusive_to_utc(end) {
          select = select.filter(sys_user::Column::CreateTime.lt(e));
        }
      }
    }

    let total = select.clone().count(&state.db_admin).await.db_err()?;
    let rows = select
      .order_by_asc(sys_user::Column::UserId)
      .offset(Some(query.pagination.offset()))
      .limit(Some(query.pagination.limit()))
      .all(&state.db_admin)
      .await
      .db_err()?;

    Ok(PageData::new(Self::attach_dept_to_users(state, rows).await?, total))
  }

  // data_scope 走原生 SQL（需要 JOIN sys_dept）
  async fn list_with_data_scope(
    state: &AppState,
    query: &UserListQuery,
    scope_sql: &str,
  ) -> AppResult<PageData<UserListItem>> {
    use sea_orm::{ConnectionTrait, DbBackend, FromQueryResult, Statement};

    let mut conditions = vec!["user2.del_flag = '0'".to_string()];
    let mut params: Vec<sea_orm::Value> = vec![];
    if let Some(tid) = tenant_context::tenant_filter_id() {
      conditions.push("user2.tenant_id = ?".to_string());
      params.push(tid.into());
    }

    if let Some(ref name) = query.user_name {
      conditions.push("user2.user_name LIKE ?".to_string());
      params.push(format!("%{name}%").into());
    }
    if let Some(ref nick) = query.nick_name {
      conditions.push("user2.nick_name LIKE ?".to_string());
      params.push(format!("%{nick}%").into());
    }
    if let Some(ref status) = query.status {
      conditions.push("user2.status = ?".to_string());
      params.push(status.clone().into());
    }
    if let Some(ref phone) = query.phonenumber {
      conditions.push("user2.phonenumber LIKE ?".to_string());
      params.push(format!("%{phone}%").into());
    }
    if let Some(dept_id) = query.dept_id {
      let dept_ids = Self::dept_filter_ids(state, dept_id).await?;
      conditions.push(format!("user2.dept_dept_id IN ({})", vec!["?"; dept_ids.len()].join(",")));
      params.extend(dept_ids.into_iter().map(|id| (id as i64).into()));
    }
    if let Some(ref p) = query.params {
      if let Some(begin) = &p.begin_time {
        if let Some(b) = qadmin_core::time_utils::biz_begin_to_utc(begin) {
          conditions.push("user2.create_time >= ?".to_string());
          params.push(b.into());
        }
      }
      if let Some(end) = &p.end_time {
        if let Some(e) = qadmin_core::time_utils::biz_end_exclusive_to_utc(end) {
          conditions.push("user2.create_time < ?".to_string());
          params.push(e.into());
        }
      }
    }
    conditions.push(format!("({scope_sql})"));

    let where_clause = conditions.join(" AND ");

    // COUNT
    let count_sql = format!(
      "SELECT COUNT(*) as cnt FROM sys_user user2 \
       LEFT JOIN sys_dept d ON user2.dept_dept_id = d.dept_id \
       WHERE {where_clause}"
    );
    let count_result = state
      .db_admin
      .query_one_raw(Statement::from_sql_and_values(DbBackend::MySql, &count_sql, params.clone()))
      .await
      .db_err()?;
    let total: u64 = count_result
      .and_then(|r| r.try_get::<i64>("", "cnt").ok())
      .unwrap_or(0) as u64;

    // DATA
    let limit = query.pagination.limit();
    let offset = query.pagination.offset();
    let data_sql = format!(
      "SELECT user2.* FROM sys_user user2 \
       LEFT JOIN sys_dept d ON user2.dept_dept_id = d.dept_id \
       WHERE {where_clause} \
       ORDER BY user2.user_id ASC LIMIT {limit} OFFSET {offset}"
    );
    let rows = state
      .db_admin
      .query_all_raw(Statement::from_sql_and_values(DbBackend::MySql, &data_sql, params))
      .await
      .db_err()?;

    let models: Vec<sys_user::Model> = rows
      .iter()
      .filter_map(|r| sys_user::Model::from_query_result(r, "").ok())
      .collect();

    Ok(PageData::new(Self::attach_dept_to_users(state, models).await?, total))
  }

  pub async fn list_all(
    state: &AppState,
    query: &UserListQuery,
    data_scope: Option<&str>,
  ) -> AppResult<Vec<sys_user::Model>> {
    if let Some(scope_sql) = data_scope {
      return Self::list_all_with_data_scope(state, query, scope_sql).await;
    }
    let mut select = sys_user::Entity::find().filter(sys_user::Column::DelFlag.eq("0"));
    // 租户隔离（对齐 NestJS tenantWhere）
    if let Some(tid) = tenant_context::tenant_filter_id() {
      select = select.filter(sys_user::Column::TenantId.eq(tid));
    }
    if let Some(ref name) = query.user_name {
      select = select.filter(sys_user::Column::UserName.contains(name));
    }
    if let Some(ref nick) = query.nick_name {
      select = select.filter(sys_user::Column::NickName.contains(nick));
    }
    if let Some(ref status) = query.status {
      select = select.filter(sys_user::Column::Status.eq(status));
    }
    if let Some(ref phone) = query.phonenumber {
      select = select.filter(sys_user::Column::Phonenumber.contains(phone));
    }
    if let Some(dept_id) = query.dept_id {
      select = select.filter(sys_user::Column::DeptId.is_in(Self::dept_filter_ids(state, dept_id).await?));
    }
    if let Some(ref params) = query.params {
      if let Some(begin) = &params.begin_time {
        if let Some(b) = qadmin_core::time_utils::biz_begin_to_utc(begin) {
          select = select.filter(sys_user::Column::CreateTime.gte(b));
        }
      }
      if let Some(end) = &params.end_time {
        if let Some(e) = qadmin_core::time_utils::biz_end_exclusive_to_utc(end) {
          select = select.filter(sys_user::Column::CreateTime.lt(e));
        }
      }
    }
    select
      .order_by_asc(sys_user::Column::UserId)
      .all(&state.db_admin)
      .await
      .db_err()
  }

  async fn list_all_with_data_scope(
    state: &AppState,
    query: &UserListQuery,
    scope_sql: &str,
  ) -> AppResult<Vec<sys_user::Model>> {
    use sea_orm::{ConnectionTrait, DbBackend, FromQueryResult, Statement};

    let mut conditions = vec!["user2.del_flag = '0'".to_string()];
    let mut params: Vec<sea_orm::Value> = vec![];
    if let Some(tid) = tenant_context::tenant_filter_id() {
      conditions.push("user2.tenant_id = ?".to_string());
      params.push(tid.into());
    }

    if let Some(ref name) = query.user_name {
      conditions.push("user2.user_name LIKE ?".to_string());
      params.push(format!("%{name}%").into());
    }
    if let Some(ref nick) = query.nick_name {
      conditions.push("user2.nick_name LIKE ?".to_string());
      params.push(format!("%{nick}%").into());
    }
    if let Some(ref status) = query.status {
      conditions.push("user2.status = ?".to_string());
      params.push(status.clone().into());
    }
    if let Some(ref phone) = query.phonenumber {
      conditions.push("user2.phonenumber LIKE ?".to_string());
      params.push(format!("%{phone}%").into());
    }
    if let Some(dept_id) = query.dept_id {
      let dept_ids = Self::dept_filter_ids(state, dept_id).await?;
      conditions.push(format!("user2.dept_dept_id IN ({})", vec!["?"; dept_ids.len()].join(",")));
      params.extend(dept_ids.into_iter().map(|id| (id as i64).into()));
    }
    if let Some(ref p) = query.params {
      if let Some(begin) = &p.begin_time {
        if let Some(b) = qadmin_core::time_utils::biz_begin_to_utc(begin) {
          conditions.push("user2.create_time >= ?".to_string());
          params.push(b.into());
        }
      }
      if let Some(end) = &p.end_time {
        if let Some(e) = qadmin_core::time_utils::biz_end_exclusive_to_utc(end) {
          conditions.push("user2.create_time < ?".to_string());
          params.push(e.into());
        }
      }
    }
    conditions.push(format!("({scope_sql})"));
    let where_clause = conditions.join(" AND ");

    let sql = format!(
      "SELECT user2.* FROM sys_user user2 \
       LEFT JOIN sys_dept d ON user2.dept_dept_id = d.dept_id \
       WHERE {where_clause} \
       ORDER BY user2.user_id ASC"
    );
    let rows = state
      .db_admin
      .query_all_raw(Statement::from_sql_and_values(DbBackend::MySql, &sql, params))
      .await
      .db_err()?;
    Ok(rows.iter().filter_map(|r| sys_user::Model::from_query_result(r, "").ok()).collect())
  }

  // 仅读取展开子部门所需的父子 ID 两列，避免全列加载 sys_dept
  pub(crate) fn dept_parent_pairs_select() -> Select<sys_dept::Entity> {
    let mut select = sys_dept::Entity::find()
      .select_only()
      .column(sys_dept::Column::DeptId)
      .column(sys_dept::Column::ParentId);
    if let Some(tid) = tenant_context::tenant_filter_id() {
      select = select.filter(sys_dept::Column::TenantId.eq(tid));
    }
    select
  }

  // 使用父子邻接表 + visited 集合线性 O(V+E) 展开目标部门及全部子孙部门（自动防环）
  pub(crate) fn expand_descendant_dept_ids(
    root_dept_id: i64,
    pairs: &[(i64, Option<i64>)],
  ) -> Vec<i32> {
    let mut children_by_parent: HashMap<i64, Vec<i64>> = HashMap::new();
    for &(dept_id, parent_id) in pairs {
      if let Some(pid) = parent_id {
        children_by_parent.entry(pid).or_default().push(dept_id);
      }
    }

    let mut visited: HashSet<i64> = HashSet::new();
    let mut ids: Vec<i32> = Vec::new();
    let mut queue: VecDeque<i64> = VecDeque::new();

    visited.insert(root_dept_id);
    queue.push_back(root_dept_id);

    while let Some(current) = queue.pop_front() {
      ids.push(current as i32);
      if let Some(children) = children_by_parent.get(&current) {
        for &child_id in children {
          if visited.insert(child_id) {
            queue.push_back(child_id);
          }
        }
      }
    }

    ids
  }

  async fn dept_filter_ids(state: &AppState, dept_id: i64) -> AppResult<Vec<i32>> {
    let pairs: Vec<(i64, Option<i64>)> = Self::dept_parent_pairs_select()
      .into_tuple()
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok(Self::expand_descendant_dept_ids(dept_id, &pairs))
  }

  async fn attach_dept_to_users(
    state: &AppState,
    users: Vec<sys_user::Model>,
  ) -> AppResult<Vec<UserListItem>> {
    let dept_ids: Vec<i64> = users
      .iter()
      .filter_map(|user| user.dept_id.map(|dept_id| dept_id as i64))
      .collect();
    let dept_map: HashMap<i64, sys_dept::Model> = if dept_ids.is_empty() {
      HashMap::new()
    } else {
      sys_dept::Entity::find()
        .filter(sys_dept::Column::DeptId.is_in(dept_ids))
        .all(&state.db_admin)
        .await
        .db_err()?
        .into_iter()
        .map(|dept| (dept.dept_id, dept))
        .collect()
    };
    Ok(users
      .into_iter()
      .map(|user| {
        let dept = user
          .dept_id
          .and_then(|dept_id| dept_map.get(&(dept_id as i64)).cloned());
        UserListItem { user, dept }
      })
      .collect())
  }

  pub async fn detail(state: &AppState, user_id: i64, data_scope: Option<&str>) -> AppResult<UserDetailResult> {
    let mut user_q = sys_user::Entity::find_by_id(user_id)
      .filter(sys_user::Column::DelFlag.eq("0"));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      user_q = user_q.filter(sys_user::Column::TenantId.eq(tid));
    }
    if let Some(scope) = data_scope {
      user_q = user_q.filter(Expr::cust(format!(
        "EXISTS (SELECT 1 FROM sys_user user2 LEFT JOIN sys_dept d ON d.dept_id = user2.dept_dept_id WHERE user2.user_id = sys_user.user_id AND ({scope}))"
      )));
    }
    let user = user_q
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| qadmin_core::i18n::biz("NOT_FOUND", None))?;

    // 用户角色
    let role_ids: Vec<i64> = sys_user_role::Entity::find()
      .filter(sys_user_role::Column::UserId.eq(user_id))
      .all(&state.db_admin)
      .await
      .db_err()?
      .into_iter()
      .map(|ur| ur.role_id)
      .collect();

    // 用户岗位
    let post_ids: Vec<i64> = sys_user_post::Entity::find()
      .filter(sys_user_post::Column::UserId.eq(user_id))
      .all(&state.db_admin)
      .await
      .db_err()?
      .into_iter()
      .map(|up| up.post_id)
      .collect();

    let dept = match user.dept_id {
      Some(dept_id) => sys_dept::Entity::find_by_id(dept_id as i64)
        .filter(sys_dept::Column::DelFlag.eq("0"))
        .one(&state.db_admin)
        .await
        .db_err()?,
      None => None,
    };
    let mut user_json = serde_json::to_value(&user).unwrap_or_default();
    if let serde_json::Value::Object(user_map) = &mut user_json {
      user_map.insert(
        "deptId".to_string(),
        user
          .dept_id
          .map(|dept_id| serde_json::Value::Number(dept_id.into()))
          .unwrap_or(serde_json::Value::Null),
      );
      user_map.insert(
        "dept".to_string(),
        dept
          .map(|dept| serde_json::to_value(dept).unwrap_or_default())
          .unwrap_or(serde_json::Value::Null),
      );
    }

    let options = Self::get_post_and_role(state).await?;

    Ok(UserDetailResult {
      user: user_json,
      role_ids,
      post_ids,
      roles: options.roles,
      posts: options.posts,
    })
  }

  // 禁止经管理接口把超级管理员角色(role_key='admin')授予账号，防绕过角色锚点保护(#21/#24)
  async fn assert_no_super_admin_role(state: &AppState, role_ids: &[i64]) -> AppResult<()> {
    if role_ids.is_empty() {
      return Ok(());
    }
    let count = sys_role::Entity::find()
      .filter(sys_role::Column::RoleId.is_in(role_ids.to_vec()))
      .filter(sys_role::Column::RoleKey.eq("admin"))
      .count(&state.db_admin)
      .await
      .db_err()?;
    if count > 0 {
      return Err(AppError::BadRequest("超级管理员角色不允许通过该接口分配".into()));
    }
    Ok(())
  }

  fn dedupe_positive_ids(ids: &[i64]) -> Vec<i64> {
    let mut unique = Vec::with_capacity(ids.len());
    let mut seen = HashSet::with_capacity(ids.len());
    for &id in ids {
      if id > 0 && seen.insert(id) {
        unique.push(id);
      }
    }
    unique
  }

  // 校验用户关联的部门、角色、岗位均存在、未删除且属于当前租户
  async fn validate_user_relations_in_tenant(
    state: &AppState,
    dept_id: Option<i64>,
    role_ids: Option<&[i64]>,
    post_ids: Option<&[i64]>,
  ) -> AppResult<(Option<Vec<i64>>, Option<Vec<i64>>)> {
    let tid = tenant_context::tenant_filter_id();

    if let Some(did) = dept_id.filter(|&id| id > 0) {
      let mut dept_q = sys_dept::Entity::find_by_id(did)
        .filter(sys_dept::Column::DelFlag.eq("0"));
      if let Some(t) = tid {
        dept_q = dept_q.filter(sys_dept::Column::TenantId.eq(t));
      }
      if dept_q.one(&state.db_admin).await.db_err()?.is_none() {
        return Err(AppError::BadRequest("部门不存在或不属于当前租户".into()));
      }
    }

    let validated_roles = if let Some(ids) = role_ids {
      let unique = Self::dedupe_positive_ids(ids);
      if !unique.is_empty() {
        let mut role_q = sys_role::Entity::find()
          .filter(sys_role::Column::RoleId.is_in(unique.clone()))
          .filter(sys_role::Column::DelFlag.eq("0"));
        if let Some(t) = tid {
          role_q = role_q.filter(sys_role::Column::TenantId.eq(t));
        }
        let matched = role_q.count(&state.db_admin).await.db_err()?;
        if matched != unique.len() as u64 {
          return Err(AppError::BadRequest("存在无效或不属于当前租户的角色".into()));
        }
      }
      Some(unique)
    } else {
      None
    };

    let validated_posts = if let Some(ids) = post_ids {
      let unique = Self::dedupe_positive_ids(ids);
      if !unique.is_empty() {
        let mut post_q = sys_post::Entity::find()
          .filter(sys_post::Column::PostId.is_in(unique.clone()));
        if let Some(t) = tid {
          post_q = post_q.filter(sys_post::Column::TenantId.eq(t));
        }
        let matched = post_q.count(&state.db_admin).await.db_err()?;
        if matched != unique.len() as u64 {
          return Err(AppError::BadRequest("存在无效或不属于当前租户的岗位".into()));
        }
      }
      Some(unique)
    } else {
      None
    };

    Ok((validated_roles, validated_posts))
  }

  pub async fn add(state: &AppState, body: CreateUserBody, create_by: &str) -> AppResult<()> {
    // 检查用户名唯一
    let exists = sys_user::Entity::find()
      .filter(sys_user::Column::UserName.eq(&body.user_name))
      .filter(sys_user::Column::DelFlag.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?;
    if exists.is_some() {
      return Err(AppError::BadRequest(format!(
        "用户名 {} 已存在",
        body.user_name
      )));
    }

    Self::assert_no_super_admin_role(state, body.role_ids.as_deref().unwrap_or(&[])).await?;
    let (validated_roles, validated_posts) = Self::validate_user_relations_in_tenant(
      state,
      body.dept_id,
      body.role_ids.as_deref(),
      body.post_ids.as_deref(),
    )
    .await?;
    let hashed = hash_bcrypt_async(body.password.clone()).await.map_err(|e| AppError::Internal(e.into()))?;
    let salt = String::new();
    let now = time_utils::now_utc();

    let user = sys_user::ActiveModel {
      user_name: Set(body.user_name),
      nick_name: Set(body.nick_name),
      password: Set(hashed),
      salt: Set(salt),
      email: Set(body.email),
      phonenumber: Set(body.phonenumber),
      sex: Set(body.sex.unwrap_or_else(|| "0".to_string())),
      status: Set(body.status.unwrap_or_else(|| "0".to_string())),
      dept_id: Set(body.dept_id.filter(|&id| id > 0).map(|dept_id| dept_id as i32)),
      allow_multi_session: Set(Some(body.allow_multi_session.unwrap_or(0))),
      del_flag: Set("0".to_string()),
      tenant_id: Set(tenant_context::tenant_for_insert()),
      create_by: Set(Some(create_by.to_string())),
      update_by: Set(Some(create_by.to_string())),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(body.remark.or(Some(String::new()))),
      ..Default::default()
    };

    let result = sys_user::Entity::insert(user)
      .exec(&state.db_admin)
      .await
      .db_err()?;
    let new_user_id = result.last_insert_id;

    // 关联角色
    if let Some(role_ids) = validated_roles {
      for role_id in role_ids {
        let ur = sys_user_role::ActiveModel {
          user_id: Set(new_user_id),
          role_id: Set(role_id),
        };
        sys_user_role::Entity::insert(ur)
          .exec(&state.db_admin)
          .await
          .db_err()?;
      }
    }

    // 关联岗位
    if let Some(post_ids) = validated_posts {
      for post_id in post_ids {
        let up = sys_user_post::ActiveModel {
          user_id: Set(new_user_id),
          post_id: Set(post_id),
        };
        sys_user_post::Entity::insert(up)
          .exec(&state.db_admin)
          .await
          .db_err()?;
      }
    }

    Ok(())
  }

  pub async fn update(state: &AppState, body: UpdateUserBody, update_by: &str) -> AppResult<()> {
    // 超管账号(user_id=1)不经用户管理编辑(防剥离其 admin 角色锚点)
    if body.user_id == 1 {
      return Err(AppError::BadRequest("超级管理员账号受保护，不允许该操作".into()));
    }
    // 角色与关联实体校验放在任何落库前，避免"用户字段已更新、关联校验才报错"的半成功状态
    Self::assert_no_super_admin_role(state, body.role_ids.as_deref().unwrap_or(&[])).await?;
    let mut find = sys_user::Entity::find_by_id(body.user_id)
      .filter(sys_user::Column::DelFlag.eq("0"));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      find = find.filter(sys_user::Column::TenantId.eq(tid));
    }
    let user = find
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("用户不存在".into()))?;
    let (validated_roles, validated_posts) = Self::validate_user_relations_in_tenant(
      state,
      body.dept_id,
      body.role_ids.as_deref(),
      body.post_ids.as_deref(),
    )
    .await?;
    let old_allow_multi_session = user.allow_multi_session;
    let old_dept_id = user.dept_id;
    let old_status = user.status.clone();
    let old_role_ids: Vec<i64> = sys_user_role::Entity::find()
      .filter(sys_user_role::Column::UserId.eq(body.user_id))
      .all(&state.db_admin)
      .await
      .db_err()?
      .into_iter()
      .map(|relation| relation.role_id)
      .collect();

    let now = time_utils::now_utc();
    let mut active: sys_user::ActiveModel = user.into();
    if let Some(nick) = body.nick_name {
      active.nick_name = Set(nick);
    }
    if let Some(email) = body.email {
      active.email = Set(Some(email));
    }
    if let Some(phone) = body.phonenumber {
      active.phonenumber = Set(Some(phone));
    }
    if let Some(sex) = body.sex {
      active.sex = Set(sex);
    }
    if let Some(dept_id) = body.dept_id {
      active.dept_id = Set(if dept_id == 0 { None } else { Some(dept_id as i32) });
    }
    if let Some(status) = body.status.as_ref() {
      active.status = Set(status.clone());
    }
    if let Some(allow_multi_session) = body.allow_multi_session {
      active.allow_multi_session = Set(Some(allow_multi_session));
    }
    if let Some(remark) = body.remark {
      active.remark = Set(Some(remark));
    }
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);

    active.update(&state.db_admin).await.db_err()?;

    // 重建角色关联
    if let Some(role_ids) = validated_roles.as_ref() {
      sys_user_role::Entity::delete_many()
        .filter(sys_user_role::Column::UserId.eq(body.user_id))
        .exec(&state.db_admin)
        .await
        .db_err()?;
      for role_id in role_ids {
        let ur = sys_user_role::ActiveModel {
          user_id: Set(body.user_id),
          role_id: Set(*role_id),
        };
        sys_user_role::Entity::insert(ur)
          .exec(&state.db_admin)
          .await
          .db_err()?;
      }
    }

    // 重建岗位关联
    if let Some(post_ids) = validated_posts {
      sys_user_post::Entity::delete_many()
        .filter(sys_user_post::Column::UserId.eq(body.user_id))
        .exec(&state.db_admin)
        .await
        .db_err()?;
      for post_id in post_ids {
        let up = sys_user_post::ActiveModel {
          user_id: Set(body.user_id),
          post_id: Set(post_id),
        };
        sys_user_post::Entity::insert(up)
          .exec(&state.db_admin)
          .await
          .db_err()?;
      }
    }

    let role_changed = if let Some(role_ids) = &validated_roles {
      let new_role_ids: std::collections::HashSet<i64> = role_ids.iter().copied().collect();
      let old_role_ids: std::collections::HashSet<i64> = old_role_ids.into_iter().collect();
      new_role_ids != old_role_ids
    } else {
      false
    };
    let dept_changed = body.dept_id.is_some()
      && old_dept_id != body.dept_id.map(|dept_id| if dept_id == 0 { 0 } else { dept_id as i32 }).filter(|dept_id| *dept_id != 0);
    let status_changed = body.status.as_deref().map(|status| status != old_status.as_str()).unwrap_or(false);
    let multi_session_turned_off = body.allow_multi_session == Some(0) && old_allow_multi_session != Some(0);

    if role_changed || dept_changed || status_changed || multi_session_turned_off {
      Self::clear_all_user_cache(state, body.user_id).await?;
    }

    Ok(())
  }

  pub async fn remove(state: &AppState, user_ids: Vec<i64>) -> AppResult<()> {
    let now = time_utils::now_utc();
    for user_id in &user_ids {
      // 不允许删除 admin (user_id=1)
      if *user_id == 1 {
        return Err(AppError::BadRequest("不允许删除超级管理员".into()));
      }
      let mut find = sys_user::Entity::find_by_id(*user_id);
      if let Some(tid) = tenant_context::tenant_filter_id() {
        find = find.filter(sys_user::Column::TenantId.eq(tid));
      }
      let user = find.one(&state.db_admin).await.db_err()?;
      if let Some(u) = user {
        let mut active: sys_user::ActiveModel = u.into();
        active.del_flag = Set("2".to_string());
        active.update_time = Set(now);
        active.update(&state.db_admin).await.db_err()?;
      }
      Self::clear_all_user_cache(state, *user_id).await?;
    }
    Ok(())
  }

  // 获取可用的岗位和角色（新增/编辑弹窗用）
  pub async fn get_post_and_role(state: &AppState) -> AppResult<PostAndRoleResult> {
    let mut post_query = sys_post::Entity::find();
    if let Some(tid) = tenant_context::tenant_filter_id() {
      post_query = post_query.filter(sys_post::Column::TenantId.eq(tid));
    }
    let posts = post_query
      .all(&state.db_admin)
      .await
      .db_err()?;
    let posts_json: Vec<serde_json::Value> = posts
      .into_iter()
      .map(|p| serde_json::to_value(p).unwrap_or_default())
      .collect();

    let mut role_query = sys_role::Entity::find()
      .filter(sys_role::Column::DelFlag.eq("0"));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      role_query = role_query.filter(sys_role::Column::TenantId.eq(tid));
    }
    let roles = role_query
      .all(&state.db_admin)
      .await
      .db_err()?;
    let roles_json: Vec<serde_json::Value> = roles
      .into_iter()
      .map(|r| serde_json::to_value(r).unwrap_or_default())
      .collect();

    Ok(PostAndRoleResult {
      posts: posts_json,
      roles: roles_json,
    })
  }

  // 获取当前用户个人资料
  pub async fn profile(state: &AppState, user_id: i64) -> AppResult<ProfileResult> {
    let user = sys_user::Entity::find_by_id(user_id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("用户不存在".into()))?;
    let dept = match user.dept_id {
      Some(dept_id) => sys_dept::Entity::find_by_id(dept_id as i64)
        .filter(sys_dept::Column::DelFlag.eq("0"))
        .one(&state.db_admin)
        .await
        .db_err()?,
      None => None,
    };

    // 用户岗位
    let post_ids: Vec<i64> = sys_user_post::Entity::find()
      .filter(sys_user_post::Column::UserId.eq(user_id))
      .all(&state.db_admin)
      .await
      .db_err()?
      .into_iter()
      .map(|up| up.post_id)
      .collect();
    let posts = if post_ids.is_empty() {
      vec![]
    } else {
      sys_post::Entity::find()
        .filter(sys_post::Column::PostId.is_in(post_ids))
        .all(&state.db_admin)
        .await
        .db_err()?
    };
    let post_group = posts
      .iter()
      .map(|p| p.post_name.as_str())
      .collect::<Vec<_>>()
      .join("、");

    // 用户角色
    let role_ids: Vec<i64> = sys_user_role::Entity::find()
      .filter(sys_user_role::Column::UserId.eq(user_id))
      .all(&state.db_admin)
      .await
      .db_err()?
      .into_iter()
      .map(|ur| ur.role_id)
      .collect();
    let roles = if role_ids.is_empty() {
      vec![]
    } else {
      sys_role::Entity::find()
        .filter(sys_role::Column::RoleId.is_in(role_ids))
        .filter(sys_role::Column::DelFlag.eq("0"))
        .all(&state.db_admin)
        .await
        .db_err()?
    };
    let role_group = roles
      .iter()
      .map(|r| r.role_name.as_str())
      .collect::<Vec<_>>()
      .join("、");

    let mut user_json = serde_json::to_value(&user).unwrap_or_default();
    if let Some(obj) = user_json.as_object_mut() {
      obj.insert(
        "deptId".to_string(),
        user
          .dept_id
          .map(|dept_id| serde_json::Value::Number(dept_id.into()))
          .unwrap_or(serde_json::Value::Null),
      );
      obj.insert(
        "dept".to_string(),
        dept
          .map(|item| serde_json::to_value(item).unwrap_or(serde_json::Value::Null))
          .unwrap_or(serde_json::Value::Null),
      );
    }

    Ok(ProfileResult {
      user: user_json,
      post_group,
      role_group,
    })
  }

  // 更新个人资料
  pub async fn update_profile(
    state: &AppState,
    user_id: i64,
    body: UpdateProfileBody,
  ) -> AppResult<()> {
    let user = sys_user::Entity::find_by_id(user_id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("用户不存在".into()))?;

    let now = time_utils::now_utc();
    let mut active: sys_user::ActiveModel = user.into();
    if let Some(nick) = body.nick_name {
      active.nick_name = Set(nick);
    }
    if let Some(phone) = body.phonenumber {
      active.phonenumber = Set(Some(phone));
    }
    if let Some(email) = body.email {
      active.email = Set(Some(email));
    }
    if let Some(sex) = body.sex {
      active.sex = Set(sex);
    }
    active.update_time = Set(now);

    active.update(&state.db_admin).await.db_err()?;
    Ok(())
  }

  // 更新头像路径
  pub async fn update_avatar(state: &AppState, user_id: i64, avatar: &str) -> AppResult<()> {
    let user = sys_user::Entity::find_by_id(user_id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("用户不存在".into()))?;

    let now = time_utils::now_utc();
    let mut active: sys_user::ActiveModel = user.into();
    active.avatar = Set(Some(avatar.to_string()));
    active.update_time = Set(now);

    active.update(&state.db_admin).await.db_err()?;
    Ok(())
  }

  // 更改自己的密码（验证旧密码）
  pub async fn update_self_pwd(
    state: &AppState,
    user_id: i64,
    body: UpdateSelfPwdBody,
  ) -> AppResult<()> {
    let user = sys_user::Entity::find_by_id(user_id)
      .filter(sys_user::Column::DelFlag.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("用户不存在".into()))?;

    if !check_bcrypt_async(body.old_password.clone(), user.password.clone()).await {
      return Err(AppError::BadRequest("旧密码错误".into()));
    }

    let hashed = hash_bcrypt_async(body.new_password.clone()).await.map_err(|e| AppError::Internal(e.into()))?;
    let now = time_utils::now_utc();
    let mut active: sys_user::ActiveModel = user.into();
    active.password = Set(hashed);
    active.salt = Set(String::new());
    active.update_time = Set(now);
    active.update(&state.db_admin).await.db_err()?;

    // 清除会话，强制重新登录
    Self::clear_all_user_cache(state, user_id).await?;

    Ok(())
  }

  // 管理员重置密码
  pub async fn reset_pwd(
    state: &AppState,
    user_id: i64,
    password: &str,
    update_by: &str,
  ) -> AppResult<()> {
    if user_id == 1 {
      return Err(AppError::BadRequest("超级管理员账号受保护，不允许该操作".into()));
    }
    let mut find = sys_user::Entity::find_by_id(user_id);
    if let Some(tid) = tenant_context::tenant_filter_id() {
      find = find.filter(sys_user::Column::TenantId.eq(tid));
    }
    let user = find
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("用户不存在".into()))?;

    let hashed = hash_bcrypt_async(password.to_string()).await.map_err(|e| AppError::Internal(e.into()))?;
    let now = time_utils::now_utc();
    let mut active: sys_user::ActiveModel = user.into();
    active.password = Set(hashed);
    active.salt = Set(String::new());
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);
    active.update(&state.db_admin).await.db_err()?;

    // 清除会话，强制重新登录
    Self::clear_all_user_cache(state, user_id).await?;

    Ok(())
  }

  // 查询用户被分配的角色和角色列表
  pub async fn auth_role(state: &AppState, user_id: i64) -> AppResult<AuthRoleResult> {
    let mut user_query = sys_user::Entity::find_by_id(user_id)
      .filter(sys_user::Column::DelFlag.eq("0"));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      user_query = user_query.filter(sys_user::Column::TenantId.eq(tid));
    }
    let user = user_query
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("用户不存在".into()))?;

    // 用户当前的 role_id 集合
    let user_role_ids: Vec<i64> = sys_user_role::Entity::find()
      .filter(sys_user_role::Column::UserId.eq(user_id))
      .all(&state.db_admin)
      .await
      .db_err()?
      .into_iter()
      .map(|ur| ur.role_id)
      .collect();

    // 全部角色
    let mut role_query = sys_role::Entity::find()
      .filter(sys_role::Column::DelFlag.eq("0"));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      role_query = role_query.filter(sys_role::Column::TenantId.eq(tid));
    }
    let all_roles = role_query
      .all(&state.db_admin)
      .await
      .db_err()?;

    // 标记 flag
    let roles_json: Vec<serde_json::Value> = all_roles
      .into_iter()
      .map(|r| {
        let flag = user_role_ids.contains(&r.role_id);
        let mut v = serde_json::to_value(r).unwrap_or_default();
        if let Some(obj) = v.as_object_mut() {
          obj.insert("flag".to_string(), serde_json::Value::Bool(flag));
        }
        v
      })
      .collect();

    let user_json = serde_json::to_value(&user).unwrap_or_default();

    Ok(AuthRoleResult {
      user: user_json,
      roles: roles_json,
    })
  }

  // 给用户分配角色（校验用户与全部角色均存在、未删除且属于当前租户）
  pub async fn update_auth_role(
    state: &AppState,
    user_id: i64,
    role_ids: Vec<i64>,
    update_by: &str,
  ) -> AppResult<()> {
    if user_id == 1 {
      return Err(AppError::BadRequest("超级管理员账号受保护，不允许该操作".into()));
    }
    Self::assert_no_super_admin_role(state, &role_ids).await?;
    let mut find = sys_user::Entity::find_by_id(user_id)
      .filter(sys_user::Column::DelFlag.eq("0"));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      find = find.filter(sys_user::Column::TenantId.eq(tid));
    }
    let user = find
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("用户不存在或不属于当前租户".into()))?;

    // 去重并校验全部角色均存在、未删除且属于当前租户（含外租户或无效角色则拒绝）
    let mut unique_role_ids = Vec::with_capacity(role_ids.len());
    let mut seen = HashSet::with_capacity(role_ids.len());
    for role_id in role_ids {
      if role_id > 0 && seen.insert(role_id) {
        unique_role_ids.push(role_id);
      }
    }
    if !unique_role_ids.is_empty() {
      let mut role_query = sys_role::Entity::find()
        .filter(sys_role::Column::RoleId.is_in(unique_role_ids.clone()))
        .filter(sys_role::Column::DelFlag.eq("0"));
      if let Some(tid) = tenant_context::tenant_filter_id() {
        role_query = role_query.filter(sys_role::Column::TenantId.eq(tid));
      }
      let matched = role_query.count(&state.db_admin).await.db_err()?;
      if matched != unique_role_ids.len() as u64 {
        return Err(AppError::BadRequest("存在无效或不属于当前租户的角色".into()));
      }
    }

    let now = time_utils::now_utc();
    let mut active: sys_user::ActiveModel = user.into();
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);
    active.update(&state.db_admin).await.db_err()?;

    // 重建角色关联
    sys_user_role::Entity::delete_many()
      .filter(sys_user_role::Column::UserId.eq(user_id))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    for role_id in unique_role_ids {
      let ur = sys_user_role::ActiveModel {
        user_id: Set(user_id),
        role_id: Set(role_id),
      };
      sys_user_role::Entity::insert(ur)
        .exec(&state.db_admin)
        .await
        .db_err()?;
    }

    // 角色变更后清除缓存
    Self::clear_all_user_cache(state, user_id).await?;

    Ok(())
  }

  // 更改用户状态
  pub async fn change_status(
    state: &AppState,
    user_id: i64,
    status: &str,
    update_by: &str,
  ) -> AppResult<()> {
    if user_id == 1 {
      return Err(AppError::BadRequest("超级管理员账号受保护，不允许该操作".into()));
    }
    let mut find = sys_user::Entity::find_by_id(user_id);
    if let Some(tid) = tenant_context::tenant_filter_id() {
      find = find.filter(sys_user::Column::TenantId.eq(tid));
    }
    let user = find
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("用户不存在".into()))?;

    let now = time_utils::now_utc();
    let mut active: sys_user::ActiveModel = user.into();
    active.status = Set(status.to_string());
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);
    active.update(&state.db_admin).await.db_err()?;

    // 禁用用户时清除缓存（踢下线）
    if status == "1" {
      Self::clear_all_user_cache(state, user_id).await?;
    }

    Ok(())
  }

  // 清除用户会话缓存（强制下线）
  pub async fn clear_all_user_cache(state: &AppState, user_id: i64) -> AppResult<()> {
    let version_key = redis_keys::admin_version(user_id);
    if state.redis.exists::<bool, _>(&version_key).await.cache_err()? {
      state.redis.incr::<i64, _>(&version_key).await.cache_err()?;
    }
    crate::login_service::LoginService::clear_sessions(state, user_id).await?;
    state.redis.del::<(), _>(redis_keys::admin_cache_keys(user_id)).await.cache_err()?;
    Ok(())
  }

  pub async fn clear_permission_cache(state: &AppState, user_id: i64) {
    let _ = state
      .redis
      .del::<(), _>(&redis_keys::admin_permissions(user_id))
      .await;
    let _ = state
      .redis
      .del::<(), _>(&redis_keys::admin_role_keys(user_id))
      .await;
    let _ = state
      .redis
      .del::<(), _>(&redis_keys::admin_roles(user_id))
      .await;
  }
}

#[cfg(test)]
mod tests {
  use std::collections::HashSet;

  use sea_orm::{DbBackend, QueryTrait};

  use super::UserService;

  fn reference_expand(root: i64, pairs: &[(i64, Option<i64>)]) -> HashSet<i32> {
    let mut ids = vec![root];
    let mut changed = true;
    while changed {
      changed = false;
      for &(dept_id, parent_id) in pairs {
        if parent_id.is_some_and(|pid| ids.contains(&pid)) && !ids.contains(&dept_id) {
          ids.push(dept_id);
          changed = true;
        }
      }
    }
    ids.into_iter().map(|id| id as i32).collect()
  }

  #[test]
  fn dept_parent_pairs_query_selects_only_id_and_parent_columns() {
    let sql = UserService::dept_parent_pairs_select()
      .build(DbBackend::MySql)
      .to_string();
    assert!(sql.contains("`sys_dept`.`dept_id`"), "missing dept_id in SQL: {sql}");
    assert!(sql.contains("`sys_dept`.`parent_dept_id`"), "missing parent_dept_id in SQL: {sql}");
    for forbidden in ["dept_name", "leader", "phone", "email", "remark", "create_time"] {
      assert!(!sql.contains(forbidden), "unexpected column {forbidden} selected in SQL: {sql}");
    }
  }

  #[test]
  fn expand_descendant_dept_ids_matches_reference_on_wide_tree_deep_chain_and_cycles() {
    // 宽树：1 个根 + 1000 个直属子部门 + 200 个无关部门
    let mut wide = vec![(1, None)];
    for id in 2..=1001 {
      wide.push((id, Some(1)));
    }
    for id in 2001..=2200 {
      wide.push((id, Some(9999)));
    }
    let wide_actual: HashSet<i32> = UserService::expand_descendant_dept_ids(1, &wide)
      .into_iter()
      .collect();
    let wide_expected = reference_expand(1, &wide);
    assert_eq!(wide_actual.len(), 1001);
    assert_eq!(wide_actual, wide_expected);

    // 深链：1000 层链路
    let mut deep = vec![(1, None)];
    for id in 2..=1001 {
      deep.push((id, Some(id - 1)));
    }
    let deep_actual: HashSet<i32> = UserService::expand_descendant_dept_ids(1, &deep)
      .into_iter()
      .collect();
    assert_eq!(deep_actual.len(), 1001);
    assert_eq!(deep_actual, (1..=1001).collect::<HashSet<i32>>());

    // 环路与自环安全终止，不重复
    let cyclic = vec![
      (10, Some(30)),
      (20, Some(10)),
      (30, Some(20)),
      (10, Some(10)),
      (40, Some(99)),
    ];
    let cyclic_actual = UserService::expand_descendant_dept_ids(10, &cyclic);
    assert_eq!(cyclic_actual.len(), 3);
    assert_eq!(
      cyclic_actual.into_iter().collect::<HashSet<i32>>(),
      HashSet::from([10, 20, 30])
    );
  }
}
