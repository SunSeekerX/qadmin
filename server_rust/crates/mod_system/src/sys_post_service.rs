use sea_orm::*;

use crate::entities::sys_post;
use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::response::PageData;
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;
use qadmin_mod_base_tenant::tenant_context;

use crate::system_dto::{CreatePostBody, PostListQuery, UpdatePostBody};

pub struct PostService;

impl PostService {
  fn apply_filters(
    mut select: Select<sys_post::Entity>,
    query: &PostListQuery,
  ) -> Select<sys_post::Entity> {
    // 租户隔离（对齐 NestJS tenantWhere）
    if let Some(tid) = tenant_context::tenant_filter_id() {
      select = select.filter(sys_post::Column::TenantId.eq(tid));
    }
    if let Some(ref code) = query.post_code {
      select = select.filter(sys_post::Column::PostCode.contains(code));
    }
    if let Some(ref name) = query.post_name {
      select = select.filter(sys_post::Column::PostName.contains(name));
    }
    if let Some(ref status) = query.status {
      select = select.filter(sys_post::Column::Status.eq(status));
    }
    select
  }

  pub async fn list(
    state: &AppState,
    query: &PostListQuery,
  ) -> AppResult<PageData<sys_post::Model>> {
    let select = Self::apply_filters(sys_post::Entity::find(), query);

    let total = select.clone().count(&state.db_admin).await.db_err()?;
    let rows = select
      .order_by_asc(sys_post::Column::PostSort)
      .offset(Some(query.pagination.offset()))
      .limit(Some(query.pagination.limit()))
      .all(&state.db_admin)
      .await
      .db_err()?;

    Ok(PageData::new(rows, total))
  }

  pub async fn list_all(
    state: &AppState,
    query: &PostListQuery,
  ) -> AppResult<Vec<sys_post::Model>> {
    let select = Self::apply_filters(sys_post::Entity::find(), query);
    select
      .order_by_asc(sys_post::Column::PostSort)
      .all(&state.db_admin)
      .await
      .db_err()
  }

  pub async fn detail(state: &AppState, post_id: i64) -> AppResult<sys_post::Model> {
    let mut q = sys_post::Entity::find_by_id(post_id);
    if let Some(tid) = tenant_context::tenant_filter_id() {
      q = q.filter(sys_post::Column::TenantId.eq(tid));
    }
    q.one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("岗位不存在".into()))
  }

  pub async fn add(state: &AppState, body: CreatePostBody, create_by: &str) -> AppResult<()> {
    // 检查岗位编码唯一（按租户）
    let mut uniq = sys_post::Entity::find().filter(sys_post::Column::PostCode.eq(&body.post_code));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      uniq = uniq.filter(sys_post::Column::TenantId.eq(tid));
    }
    let exists = uniq.one(&state.db_admin).await.db_err()?;
    if exists.is_some() {
      return Err(AppError::BadRequest(format!(
        "岗位编码 {} 已存在",
        body.post_code
      )));
    }

    let now = time_utils::now_utc();
    let post = sys_post::ActiveModel {
      post_code: Set(body.post_code),
      post_name: Set(body.post_name),
      post_sort: Set(body.post_sort.unwrap_or(0)),
      status: Set(body.status.unwrap_or_else(|| "0".to_string())),
      tenant_id: Set(tenant_context::tenant_for_insert()),
      create_by: Set(Some(create_by.to_string())),
      update_by: Set(Some(create_by.to_string())),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(body.remark.or(Some(String::new()))),
      ..Default::default()
    };

    sys_post::Entity::insert(post)
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  pub async fn update(state: &AppState, body: UpdatePostBody, update_by: &str) -> AppResult<()> {
    let mut find = sys_post::Entity::find_by_id(body.post_id);
    if let Some(tid) = tenant_context::tenant_filter_id() {
      find = find.filter(sys_post::Column::TenantId.eq(tid));
    }
    let post = find
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("岗位不存在".into()))?;

    let now = time_utils::now_utc();
    let mut active: sys_post::ActiveModel = post.into();
    if let Some(code) = body.post_code {
      active.post_code = Set(code);
    }
    if let Some(name) = body.post_name {
      active.post_name = Set(name);
    }
    if let Some(sort) = body.post_sort {
      active.post_sort = Set(sort);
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

  pub async fn remove(state: &AppState, post_ids: Vec<i64>) -> AppResult<()> {
    let mut del =
      sys_post::Entity::delete_many().filter(sys_post::Column::PostId.is_in(post_ids));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      del = del.filter(sys_post::Column::TenantId.eq(tid));
    }
    del.exec(&state.db_admin).await.db_err()?;
    Ok(())
  }
}
