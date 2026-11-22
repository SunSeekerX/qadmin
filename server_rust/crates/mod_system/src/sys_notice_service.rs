use sea_orm::*;

use crate::entities::sys_notice;
use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::response::PageData;
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;
use qadmin_mod_base_tenant::tenant_context;

use crate::system_dto::{CreateNoticeBody, NoticeListQuery, UpdateNoticeBody};

pub struct NoticeService;

impl NoticeService {
  pub async fn list(
    state: &AppState,
    query: &NoticeListQuery,
  ) -> AppResult<PageData<sys_notice::Model>> {
    let mut select = sys_notice::Entity::find();

    // 租户隔离（对齐 NestJS tenantWhere）
    if let Some(tid) = tenant_context::tenant_filter_id() {
      select = select.filter(sys_notice::Column::TenantId.eq(tid));
    }
    if let Some(ref title) = query.notice_title {
      select = select.filter(sys_notice::Column::NoticeTitle.contains(title));
    }
    if let Some(ref nt) = query.notice_type {
      select = select.filter(sys_notice::Column::NoticeType.eq(nt));
    }
    if let Some(ref status) = query.status {
      select = select.filter(sys_notice::Column::Status.eq(status));
    }
    if let Some(ref by) = query.create_by {
      select = select.filter(sys_notice::Column::CreateBy.contains(by));
    }

    let total = select.clone().count(&state.db_admin).await.db_err()?;
    let rows = select
      .order_by_desc(sys_notice::Column::NoticeId)
      .offset(Some(query.pagination.offset()))
      .limit(Some(query.pagination.limit()))
      .all(&state.db_admin)
      .await
      .db_err()?;

    Ok(PageData::new(rows, total))
  }

  pub async fn detail(state: &AppState, notice_id: i64) -> AppResult<sys_notice::Model> {
    let mut q = sys_notice::Entity::find_by_id(notice_id);
    if let Some(tid) = tenant_context::tenant_filter_id() {
      q = q.filter(sys_notice::Column::TenantId.eq(tid));
    }
    q.one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("通知不存在".into()))
  }

  pub async fn add(state: &AppState, body: CreateNoticeBody, create_by: &str) -> AppResult<()> {
    let now = time_utils::now_utc();
    let model = sys_notice::ActiveModel {
      notice_title: Set(body.notice_title),
      notice_type: Set(body.notice_type),
      notice_content: Set(body.notice_content),
      status: Set(body.status.unwrap_or_else(|| "0".to_string())),
      tenant_id: Set(tenant_context::tenant_for_insert()),
      create_by: Set(Some(create_by.to_string())),
      update_by: Set(Some(create_by.to_string())),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(body.remark.or(Some(String::new()))),
      ..Default::default()
    };

    sys_notice::Entity::insert(model)
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  pub async fn update(state: &AppState, body: UpdateNoticeBody, update_by: &str) -> AppResult<()> {
    let mut find = sys_notice::Entity::find_by_id(body.notice_id);
    if let Some(tid) = tenant_context::tenant_filter_id() {
      find = find.filter(sys_notice::Column::TenantId.eq(tid));
    }
    let item = find
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("通知不存在".into()))?;

    let now = time_utils::now_utc();
    let mut active: sys_notice::ActiveModel = item.into();
    if let Some(title) = body.notice_title {
      active.notice_title = Set(title);
    }
    if let Some(nt) = body.notice_type {
      active.notice_type = Set(nt);
    }
    if body.notice_content.is_some() {
      active.notice_content = Set(body.notice_content);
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

  pub async fn remove(state: &AppState, notice_ids: Vec<i64>) -> AppResult<()> {
    let mut del = sys_notice::Entity::delete_many()
      .filter(sys_notice::Column::NoticeId.is_in(notice_ids));
    if let Some(tid) = tenant_context::tenant_filter_id() {
      del = del.filter(sys_notice::Column::TenantId.eq(tid));
    }
    del.exec(&state.db_admin).await.db_err()?;
    Ok(())
  }
}
