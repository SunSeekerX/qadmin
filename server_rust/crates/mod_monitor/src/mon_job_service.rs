use sea_orm::*;

use crate::entities::{monitor_job, monitor_job_log};
use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::response::PageData;
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

use crate::monitor_dto::{CreateJobBody, JobListQuery, JobLogListQuery, UpdateJobBody};
use crate::mon_job_scheduler;

pub struct JobService;

// 校验 invoke_target 是已注册的 handler key（对齐 NestJS analysisinvokeTarget）
fn assert_invoke_target(target: &str) -> AppResult<()> {
  if mon_job_scheduler::is_registered(target) {
    Ok(())
  } else {
    Err(AppError::BadRequest(format!("调用目标未注册: {target}")))
  }
}

impl JobService {
  pub async fn list(
    state: &AppState,
    query: &JobListQuery,
  ) -> AppResult<PageData<monitor_job::Model>> {
    let mut select = monitor_job::Entity::find();

    if let Some(ref name) = query.job_name {
      select = select.filter(monitor_job::Column::JobName.contains(name));
    }
    if let Some(ref group) = query.job_group {
      select = select.filter(monitor_job::Column::JobGroup.eq(group));
    }
    if let Some(ref status) = query.status {
      select = select.filter(monitor_job::Column::Status.eq(status));
    }

    let total = select.clone().count(&state.db_admin).await.db_err()?;
    let rows = select
      .order_by_desc(monitor_job::Column::JobId)
      .offset(Some(query.pagination.offset()))
      .limit(Some(query.pagination.limit()))
      .all(&state.db_admin)
      .await
      .db_err()?;

    Ok(PageData::new(rows, total))
  }

  pub async fn detail(state: &AppState, job_id: i64) -> AppResult<monitor_job::Model> {
    monitor_job::Entity::find_by_id(job_id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("定时任务不存在".into()))
  }

  pub async fn add(state: &AppState, body: CreateJobBody, create_by: &str) -> AppResult<()> {
    let target = body
      .invoke_target
      .as_deref()
      .ok_or_else(|| AppError::BadRequest("调用目标不能为空".into()))?;
    assert_invoke_target(target)?;

    let now = time_utils::now_utc();
    let model = monitor_job::ActiveModel {
      job_name: Set(body.job_name),
      job_group: Set(body.job_group),
      invoke_target: Set(body.invoke_target),
      cron_expression: Set(body.cron_expression),
      misfire_policy: Set(body.misfire_policy),
      concurrent: Set(body.concurrent.unwrap_or_else(|| "1".to_string())),
      status: Set(body.status.unwrap_or_else(|| "0".to_string())),
      tenant_scope: Set(body.tenant_scope.unwrap_or_else(|| "0".to_string())),
      create_by: Set(Some(create_by.to_string())),
      update_by: Set(Some(create_by.to_string())),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(body.remark.or(Some(String::new()))),
      ..Default::default()
    };

    monitor_job::Entity::insert(model)
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  pub async fn update(state: &AppState, body: UpdateJobBody, update_by: &str) -> AppResult<()> {
    let item = monitor_job::Entity::find_by_id(body.job_id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("定时任务不存在".into()))?;

    if let Some(ref target) = body.invoke_target {
      assert_invoke_target(target)?;
    }

    let now = time_utils::now_utc();
    let mut active: monitor_job::ActiveModel = item.into();
    if let Some(name) = body.job_name {
      active.job_name = Set(name);
    }
    if let Some(group) = body.job_group {
      active.job_group = Set(group);
    }
    if body.invoke_target.is_some() {
      active.invoke_target = Set(body.invoke_target);
    }
    if body.cron_expression.is_some() {
      active.cron_expression = Set(body.cron_expression);
    }
    if body.misfire_policy.is_some() {
      active.misfire_policy = Set(body.misfire_policy);
    }
    if let Some(concurrent) = body.concurrent {
      active.concurrent = Set(concurrent);
    }
    if let Some(status) = body.status {
      active.status = Set(status);
    }
    if let Some(tenant_scope) = body.tenant_scope {
      active.tenant_scope = Set(tenant_scope);
    }
    if body.remark.is_some() {
      active.remark = Set(body.remark);
    }
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);

    active.update(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn remove(state: &AppState, job_ids: Vec<i64>) -> AppResult<()> {
    monitor_job::Entity::delete_many()
      .filter(monitor_job::Column::JobId.is_in(job_ids))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  pub async fn change_status(state: &AppState, job_id: i64, status: &str) -> AppResult<()> {
    let item = monitor_job::Entity::find_by_id(job_id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("定时任务不存在".into()))?;

    let now = time_utils::now_utc();
    let mut active: monitor_job::ActiveModel = item.into();
    active.status = Set(status.to_string());
    active.update_time = Set(now);
    active.update(&state.db_admin).await.db_err()?;
    Ok(())
  }

  // 全部任务（导出用，无分页），filter 与 list 一致
  pub async fn list_all(
    state: &AppState,
    query: &JobListQuery,
  ) -> AppResult<Vec<monitor_job::Model>> {
    let mut select = monitor_job::Entity::find();
    if let Some(ref name) = query.job_name {
      select = select.filter(monitor_job::Column::JobName.contains(name));
    }
    if let Some(ref group) = query.job_group {
      select = select.filter(monitor_job::Column::JobGroup.eq(group));
    }
    if let Some(ref status) = query.status {
      select = select.filter(monitor_job::Column::Status.eq(status));
    }
    select
      .order_by_desc(monitor_job::Column::JobId)
      .all(&state.db_admin)
      .await
      .db_err()
  }

  // 手动执行一次（对齐 NestJS once）
  pub async fn once(state: &AppState, job_id: i64) -> AppResult<()> {
    let job = Self::detail(state, job_id).await?;
    mon_job_scheduler::run_once(state, &job).await
  }

  // 调度日志分页查询
  pub async fn job_log_list(
    state: &AppState,
    query: &JobLogListQuery,
  ) -> AppResult<PageData<monitor_job_log::Model>> {
    let select = Self::apply_log_filters(query);
    let total = select.clone().count(&state.db_admin).await.db_err()?;
    let rows = select
      .order_by_asc(monitor_job_log::Column::CreateTime)
      .offset(Some(query.pagination.offset()))
      .limit(Some(query.pagination.limit()))
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok(PageData::new(rows, total))
  }

  // 调度日志全部（导出用）
  pub async fn job_log_list_all(
    state: &AppState,
    query: &JobLogListQuery,
  ) -> AppResult<Vec<monitor_job_log::Model>> {
    Self::apply_log_filters(query)
      .order_by_asc(monitor_job_log::Column::CreateTime)
      .all(&state.db_admin)
      .await
      .db_err()
  }

  fn apply_log_filters(query: &JobLogListQuery) -> Select<monitor_job_log::Entity> {
    let mut select = monitor_job_log::Entity::find();
    if let Some(ref name) = query.job_name {
      select = select.filter(monitor_job_log::Column::JobName.contains(name));
    }
    if let Some(ref group) = query.job_group {
      select = select.filter(monitor_job_log::Column::JobGroup.eq(group));
    }
    if let Some(ref status) = query.status {
      select = select.filter(monitor_job_log::Column::Status.eq(status));
    }
    if let Some(ref params) = query.params {
      if let Some(begin) = &params.begin_time {
        if let Some(b) = qadmin_core::time_utils::biz_begin_to_utc(begin) {
          select = select.filter(monitor_job_log::Column::CreateTime.gte(b));
        }
      }
      if let Some(end) = &params.end_time {
        if let Some(e) = qadmin_core::time_utils::biz_end_exclusive_to_utc(end) {
          select = select.filter(monitor_job_log::Column::CreateTime.lt(e));
        }
      }
    }
    select
  }

  // 清空调度日志
  pub async fn clean_job_log(state: &AppState) -> AppResult<()> {
    monitor_job_log::Entity::delete_many()
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  // 删除调度日志
  pub async fn delete_job_log(state: &AppState, log_ids: Vec<i64>) -> AppResult<()> {
    monitor_job_log::Entity::delete_many()
      .filter(monitor_job_log::Column::JobLogId.is_in(log_ids))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }
}
