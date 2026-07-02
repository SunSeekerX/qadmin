// 监控模块实体定义
// 对标 NestJS: server/src/modules/monitor/mon_log_*.entity.ts

use sea_orm::entity::prelude::*;
use serde::{Deserialize, Serialize};

// ========== monitor_oper_log ==========
pub mod monitor_oper_log {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "mon_oper_log")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub oper_id: i64,
    #[sea_orm(column_type = "String(StringLen::N(50))", nullable)]
    pub title: Option<String>,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub business_type: String,
    #[sea_orm(column_type = "String(StringLen::N(100))", nullable)]
    pub method: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(10))", nullable)]
    pub request_method: Option<String>,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub operator_type: String,
    #[sea_orm(column_type = "String(StringLen::N(50))", nullable)]
    pub oper_name: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(50))", nullable)]
    pub dept_name: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(255))", nullable)]
    pub oper_url: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(128))", nullable)]
    pub oper_ip: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(255))", nullable)]
    pub oper_location: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(2000))", nullable)]
    pub oper_param: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(2000))", nullable)]
    pub json_result: Option<String>,
    pub status: Option<i32>,
    #[sea_orm(column_name = "errorMsg", column_type = "String(StringLen::N(2000))", nullable)]
    pub error_msg: Option<String>,
    pub oper_time: Option<DateTime>,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}

// ========== monitor_logininfor ==========
pub mod monitor_logininfor {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "mon_logininfor")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub info_id: i64,
    #[sea_orm(column_type = "String(StringLen::N(50))", nullable)]
    pub user_name: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(128))", nullable)]
    pub ipaddr: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(255))", nullable)]
    pub login_location: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(50))", nullable)]
    pub browser: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(50))", nullable)]
    pub os: Option<String>,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
    #[sea_orm(column_type = "String(StringLen::N(255))", nullable)]
    pub msg: Option<String>,
    pub login_time: Option<DateTime>,
    // 风险评分
    pub risk_score: Option<u8>,
    #[sea_orm(column_type = "String(StringLen::N(255))", nullable)]
    pub risk_detail: Option<String>,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}

// ========== monitor_job ==========
pub mod monitor_job {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_job")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub job_id: i64,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub job_name: String,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub job_group: String,
    #[sea_orm(column_type = "String(StringLen::N(225))", nullable)]
    pub invoke_target: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(225))", nullable)]
    pub cron_expression: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(20))", nullable)]
    pub misfire_policy: Option<String>,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub concurrent: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
    // 租户范围（0系统级忽略租户 1按租户遍历），对齐 NestJS MonJob.tenantScope
    #[sea_orm(column_type = "Char(Some(1))")]
    pub tenant_scope: String,
    // BaseFields
    pub create_time: DateTime,
    pub update_time: DateTime,
    #[sea_orm(column_type = "String(StringLen::N(30))", nullable)]
    pub create_by: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(30))", nullable)]
    pub update_by: Option<String>,
    #[sea_orm(column_type = "Text", nullable)]
    pub remark: Option<String>,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}

// ========== sys_table_size_snapshot ==========
pub mod sys_table_size_snapshot {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_table_size_snapshot")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i32,
    pub snapshot_at: DateTime,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub table_name: String,
    #[sea_orm(column_type = "String(StringLen::N(20))")]
    pub table_rows: String,
    #[sea_orm(column_type = "Decimal(Some((12, 2)))")]
    pub data_size_mb: Decimal,
    #[sea_orm(column_type = "Decimal(Some((12, 2)))")]
    pub index_size_mb: Decimal,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}

// ========== monitor_job_log ==========
pub mod monitor_job_log {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "mon_job_log")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub job_log_id: i64,
    #[sea_orm(column_type = "String(StringLen::N(64))", nullable)]
    pub job_name: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(64))", nullable)]
    pub job_group: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(500))", nullable)]
    pub invoke_target: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(500))", nullable)]
    pub job_message: Option<String>,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
    #[sea_orm(column_type = "String(StringLen::N(2000))", nullable)]
    pub exception_info: Option<String>,
    pub create_time: Option<DateTime>,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}
