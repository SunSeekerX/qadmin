// 社交登录模块实体，对齐 NestJS social。三表全局共享
use sea_orm::entity::prelude::*;
use serde::{Deserialize, Serialize};

pub mod social_client {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "social_client")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i64,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub name: String,
    #[sea_orm(column_type = "String(StringLen::N(32))")]
    pub r#type: String,
    #[sea_orm(column_type = "String(StringLen::N(256))")]
    pub client_id: String,
    #[serde(skip_serializing)]
    #[sea_orm(column_type = "String(StringLen::N(256))")]
    pub client_secret: String,
    #[sea_orm(column_type = "String(StringLen::N(512))")]
    pub authorize_url: String,
    #[sea_orm(column_type = "String(StringLen::N(512))")]
    pub token_url: String,
    #[sea_orm(column_type = "String(StringLen::N(512))")]
    pub user_info_url: String,
    #[sea_orm(column_type = "String(StringLen::N(128))")]
    pub scope: String,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub openid_field: String,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub nickname_field: String,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub avatar_field: String,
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

pub mod social_user {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "social_user")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i64,
    #[sea_orm(column_type = "String(StringLen::N(32))")]
    pub client_type: String,
    #[sea_orm(column_type = "String(StringLen::N(256))")]
    pub openid: String,
    #[sea_orm(column_type = "String(StringLen::N(128))")]
    pub nickname: String,
    #[sea_orm(column_type = "String(StringLen::N(512))")]
    pub avatar: String,
    #[sea_orm(column_type = "Text", nullable)]
    pub raw_info: Option<String>,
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

pub mod social_user_bind {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "social_user_bind")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i64,
    pub user_id: i32,
    #[sea_orm(column_type = "String(StringLen::N(32))")]
    pub client_type: String,
    pub social_user_id: i32,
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
