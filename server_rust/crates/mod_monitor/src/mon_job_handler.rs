use axum::extract::{Path, Query, State};
use axum::{Extension, Json};
use fred::prelude::*;
use validator::Validate;

use crate::entities::{monitor_job, monitor_job_log};
use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::extract::{QsForm, QsQuery};
use qadmin_core::redis_keys;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;

use crate::monitor_dto::{
  ChangeStatusBody, CreateJobBody, JobListQuery, JobLogListQuery, JobRunBody, UpdateJobBody,
};
use crate::mon_job_service::JobService;

pub async fn list(
  State(state): State<AppState>,
  Query(query): Query<JobListQuery>,
) -> AppResult<ApiResponse<PageData<monitor_job::Model>>> {
  let result = JobService::list(&state, &query).await?;
  Ok(ApiResponse::success(result))
}

pub async fn detail(
  State(state): State<AppState>,
  Path(job_id): Path<i64>,
) -> AppResult<ApiResponse<monitor_job::Model>> {
  let result = JobService::detail(&state, job_id).await?;
  Ok(ApiResponse::success(result))
}

pub async fn add(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<CreateJobBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let create_by = get_user_name(&state, user.user_id).await;
  JobService::add(&state, body, &create_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn update(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UpdateJobBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let update_by = get_user_name(&state, user.user_id).await;
  JobService::update(&state, body, &update_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn remove(
  State(state): State<AppState>,
  Path(job_ids): Path<String>,
) -> AppResult<ApiResponse<()>> {
  let ids: Vec<i64> = job_ids
    .split(',')
    .filter_map(|s| s.trim().parse().ok())
    .collect();
  JobService::remove(&state, ids).await?;
  Ok(ApiResponse::ok())
}

pub async fn change_status(
  State(state): State<AppState>,
  Json(body): Json<ChangeStatusBody>,
) -> AppResult<ApiResponse<()>> {
  JobService::change_status(&state, body.job_id, &body.status).await?;
  Ok(ApiResponse::ok())
}

// 执行一次（手动触发）
pub async fn run(
  State(state): State<AppState>,
  Json(body): Json<JobRunBody>,
) -> AppResult<ApiResponse<()>> {
  JobService::once(&state, body.job_id).await?;
  Ok(ApiResponse::ok())
}

// 导出定时任务
pub async fn export(
  State(state): State<AppState>,
  QsForm(query): QsForm<JobListQuery>,
) -> Result<impl axum::response::IntoResponse, AppError> {
  let jobs = JobService::list_all(&state, &query).await?;
  let headers = &[
    "任务ID",
    "任务名称",
    "任务组名",
    "调用目标",
    "cron表达式",
    "并发",
    "状态",
    "创建时间",
  ];
  let rows: Vec<Vec<String>> = jobs
    .iter()
    .map(|j| {
      vec![
        j.job_id.to_string(),
        j.job_name.clone(),
        j.job_group.clone(),
        j.invoke_target.clone().unwrap_or_default(),
        j.cron_expression.clone().unwrap_or_default(),
        j.concurrent.clone(),
        j.status.clone(),
        qadmin_core::time_utils::format_biz_time(&j.create_time),
      ]
    })
    .collect();
  let data = qadmin_core::excel::write_csv(headers, &rows);
  Ok(qadmin_core::excel::CsvDownload {
    filename: "jobs.csv".to_string(),
    data,
  })
}

// 调度日志分页
pub async fn job_log_list(
  State(state): State<AppState>,
  QsQuery(query): QsQuery<JobLogListQuery>,
) -> AppResult<ApiResponse<PageData<monitor_job_log::Model>>> {
  let result = JobService::job_log_list(&state, &query).await?;
  Ok(ApiResponse::success(result))
}

// 清空调度日志
pub async fn job_log_clean(State(state): State<AppState>) -> AppResult<ApiResponse<()>> {
  JobService::clean_job_log(&state).await?;
  Ok(ApiResponse::ok())
}

// 删除调度日志
pub async fn job_log_remove(
  State(state): State<AppState>,
  Path(job_log_ids): Path<String>,
) -> AppResult<ApiResponse<()>> {
  let ids: Vec<i64> = job_log_ids
    .split(',')
    .filter_map(|s| s.trim().parse().ok())
    .collect();
  JobService::delete_job_log(&state, ids).await?;
  Ok(ApiResponse::ok())
}

// 导出调度日志
pub async fn job_log_export(
  State(state): State<AppState>,
  QsForm(query): QsForm<JobLogListQuery>,
) -> Result<impl axum::response::IntoResponse, AppError> {
  let logs = JobService::job_log_list_all(&state, &query).await?;
  let headers = &[
    "日志ID",
    "任务名称",
    "任务组名",
    "调用目标",
    "日志信息",
    "状态",
    "异常信息",
    "执行时间",
  ];
  let rows: Vec<Vec<String>> = logs
    .iter()
    .map(|l| {
      vec![
        l.job_log_id.to_string(),
        l.job_name.clone().unwrap_or_default(),
        l.job_group.clone().unwrap_or_default(),
        l.invoke_target.clone().unwrap_or_default(),
        l.job_message.clone().unwrap_or_default(),
        l.status.clone(),
        l.exception_info.clone().unwrap_or_default(),
        l.create_time
          .map(|t| qadmin_core::time_utils::format_biz_time(&t))
          .unwrap_or_default(),
      ]
    })
    .collect();
  let data = qadmin_core::excel::write_csv(headers, &rows);
  Ok(qadmin_core::excel::CsvDownload {
    filename: "job_logs.csv".to_string(),
    data,
  })
}

async fn get_user_name(state: &AppState, user_id: i64) -> String {
  let key = redis_keys::admin_name(user_id);
  state
    .redis
    .get::<Option<String>, _>(&key)
    .await
    .unwrap_or(None)
    .unwrap_or_else(|| "admin".to_string())
}
