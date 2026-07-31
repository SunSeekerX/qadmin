use serde::{Deserialize, Serialize};
use validator::Validate;

use qadmin_core::pagination::PaginationParams;

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TableDataQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub filter_column: Option<String>,
  pub filter_value: Option<String>,
  pub filter_mode: Option<String>, // "exact" | "like"
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct JobListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub job_name: Option<String>,
  pub job_group: Option<String>,
  pub status: Option<String>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct JobLogListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub job_name: Option<String>,
  pub job_group: Option<String>,
  pub status: Option<String>,
  pub params: Option<ParamsDto>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct JobRunBody {
  pub job_id: i64,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateJobBody {
  #[validate(length(min = 1, max = 64, message = "任务名称长度应为1-64"))]
  pub job_name: String,
  #[validate(length(min = 1, max = 64, message = "任务组名长度应为1-64"))]
  pub job_group: String,
  pub invoke_target: Option<String>,
  pub cron_expression: Option<String>,
  pub misfire_policy: Option<String>,
  pub concurrent: Option<String>,
  pub status: Option<String>,
  pub tenant_scope: Option<String>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdateJobBody {
  pub job_id: i64,
  pub job_name: Option<String>,
  pub job_group: Option<String>,
  pub invoke_target: Option<String>,
  pub cron_expression: Option<String>,
  pub misfire_policy: Option<String>,
  pub concurrent: Option<String>,
  pub status: Option<String>,
  pub tenant_scope: Option<String>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ChangeStatusBody {
  pub job_id: i64,
  pub status: String,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ParamsDto {
  pub begin_time: Option<String>,
  pub end_time: Option<String>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct OperLogListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub title: Option<String>,
  pub business_type: Option<String>,
  pub oper_name: Option<String>,
  pub status: Option<i32>,
  pub params: Option<ParamsDto>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct LoginInforListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub user_name: Option<String>,
  pub ipaddr: Option<String>,
  pub status: Option<String>,
  pub params: Option<ParamsDto>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct OnlineListQuery {
  pub user_name: Option<String>,
  pub ipaddr: Option<String>,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct OnlineUser {
  pub token_id: String,
  pub user_name: String,
  pub dept_name: String,
  pub ipaddr: String,
  pub login_location: String,
  pub browser: String,
  pub os: String,
  pub login_time: String,
  // 会话剩余秒数，-1=无过期时间
  pub expire_sec: i64,
  // 会话过期时刻（UTC 裸串，expire_sec<0 时为空串）
  pub expire_time: String,
}
