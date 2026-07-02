use axum::extract::{Path, State};
use serde::Serialize;

use crate::entities::{monitor_logininfor, monitor_oper_log};
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::extract::{QsForm, QsQuery};
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;

use crate::monitor_dto::{LoginInforListQuery, OperLogListQuery};
use crate::mon_log_service::LogService;

// ========== 操作日志 ==========

pub async fn oper_list(
  State(state): State<AppState>,
  QsQuery(query): QsQuery<OperLogListQuery>,
) -> AppResult<ApiResponse<PageData<monitor_oper_log::Model>>> {
  let result = LogService::oper_list(&state, &query).await?;
  Ok(ApiResponse::success(result))
}

pub async fn oper_remove(
  State(state): State<AppState>,
  Path(oper_ids): Path<String>,
) -> AppResult<ApiResponse<()>> {
  let ids: Vec<i64> = oper_ids
    .split(',')
    .filter_map(|s| s.trim().parse().ok())
    .collect();
  LogService::oper_remove(&state, ids).await?;
  Ok(ApiResponse::ok())
}

pub async fn oper_clean(State(state): State<AppState>) -> AppResult<ApiResponse<()>> {
  LogService::oper_clean(&state).await?;
  Ok(ApiResponse::ok())
}

pub async fn oper_export(
  State(state): State<AppState>,
  QsForm(query): QsForm<OperLogListQuery>,
) -> Result<impl axum::response::IntoResponse, AppError> {
  let logs = LogService::oper_list_all(&state, &query).await?;
  let headers = &[
    "日志ID",
    "操作模块",
    "业务类型",
    "操作人",
    "操作时间",
    "状态",
  ];
  let rows: Vec<Vec<String>> = logs
    .iter()
    .map(|l| {
      vec![
        l.oper_id.to_string(),
        l.title.clone().unwrap_or_default(),
        l.business_type.clone(),
        l.oper_name.clone().unwrap_or_default(),
        l.oper_time
          .map(|t| qadmin_core::time_utils::format_biz_time(&t))
          .unwrap_or_default(),
        l.status.map(|s| s.to_string()).unwrap_or_default(),
      ]
    })
    .collect();
  let data = qadmin_core::excel::write_csv(headers, &rows);
  Ok(qadmin_core::excel::CsvDownload {
    filename: "oper_logs.csv".to_string(),
    data,
  })
}

// ========== 登录日志 ==========

pub async fn login_list(
  State(state): State<AppState>,
  QsQuery(query): QsQuery<LoginInforListQuery>,
) -> AppResult<ApiResponse<PageData<monitor_logininfor::Model>>> {
  let result = LogService::login_list(&state, &query).await?;
  Ok(ApiResponse::success(result))
}

pub async fn login_remove(
  State(state): State<AppState>,
  Path(info_ids): Path<String>,
) -> AppResult<ApiResponse<()>> {
  let ids: Vec<i64> = info_ids
    .split(',')
    .filter_map(|s| s.trim().parse().ok())
    .collect();
  LogService::login_remove(&state, ids).await?;
  Ok(ApiResponse::ok())
}

pub async fn login_clean(State(state): State<AppState>) -> AppResult<ApiResponse<()>> {
  LogService::login_clean(&state).await?;
  Ok(ApiResponse::ok())
}

pub async fn login_export(
  State(state): State<AppState>,
  QsForm(query): QsForm<LoginInforListQuery>,
) -> Result<impl axum::response::IntoResponse, AppError> {
  let logs = LogService::login_list_all(&state, &query).await?;
  let headers = &[
    "日志ID",
    "用户名",
    "IP地址",
    "登录地点",
    "浏览器",
    "操作系统",
    "状态",
    "登录时间",
  ];
  let rows: Vec<Vec<String>> = logs
    .iter()
    .map(|l| {
      vec![
        l.info_id.to_string(),
        l.user_name.clone().unwrap_or_default(),
        l.ipaddr.clone().unwrap_or_default(),
        l.login_location.clone().unwrap_or_default(),
        l.browser.clone().unwrap_or_default(),
        l.os.clone().unwrap_or_default(),
        l.status.clone(),
        l.login_time
          .map(|t| qadmin_core::time_utils::format_biz_time(&t))
          .unwrap_or_default(),
      ]
    })
    .collect();
  let data = qadmin_core::excel::write_csv(headers, &rows);
  Ok(qadmin_core::excel::CsvDownload {
    filename: "login_logs.csv".to_string(),
    data,
  })
}

pub async fn login_unlock(
  State(state): State<AppState>,
  Path(user_name): Path<String>,
) -> AppResult<ApiResponse<()>> {
  LogService::login_unlock(&state, &user_name).await?;
  Ok(ApiResponse::ok())
}
