// 短信模块实体，对齐 NestJS sms。三表全局共享
use sea_orm::entity::prelude::*;
use serde::{Deserialize, Serialize};

pub mod sms_channel {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sms_channel")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i64,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub signature: String,
    #[sea_orm(column_type = "String(StringLen::N(32))")]
    pub code: String,
    #[sea_orm(column_type = "String(StringLen::N(255))")]
    pub api_url: String,
    #[sea_orm(column_type = "String(StringLen::N(128))")]
    pub api_key: String,
    #[serde(skip_serializing)]
    #[sea_orm(column_type = "String(StringLen::N(256))")]
    pub api_secret: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
    pub create_time: DateTime,
    pub update_time: DateTime,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub create_by: String,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub update_by: String,
    #[sea_orm(column_type = "String(StringLen::N(255))", nullable)]
    pub remark: Option<String>,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}
  impl ActiveModelBehavior for ActiveModel {}
}

pub mod sms_template {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sms_template")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i64,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub code: String,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub name: String,
    #[sea_orm(column_type = "Text")]
    pub content: String,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub api_template_id: String,
    pub channel_id: i32,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
    pub create_time: DateTime,
    pub update_time: DateTime,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub create_by: String,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub update_by: String,
    #[sea_orm(column_type = "String(StringLen::N(255))", nullable)]
    pub remark: Option<String>,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}
  impl ActiveModelBehavior for ActiveModel {}
}

pub mod sms_log {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sms_log")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i64,
    pub channel_id: i32,
    pub template_id: i32,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub template_code: String,
    #[sea_orm(column_type = "String(StringLen::N(20))")]
    pub mobile: String,
    #[sea_orm(column_type = "Text", nullable)]
    pub content: Option<String>,
    #[sea_orm(column_type = "Text", nullable)]
    pub params: Option<String>,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub send_status: String,
    #[sea_orm(column_type = "String(StringLen::N(512))")]
    pub error_msg: String,
    pub create_time: DateTime,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}
  impl ActiveModelBehavior for ActiveModel {}
}
