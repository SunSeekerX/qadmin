// 文件管理模块实体，对齐 NestJS infra/file。两表全局共享
use sea_orm::entity::prelude::*;
use serde::{Deserialize, Serialize};

pub mod file_config {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "file_config")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i64,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub name: String,
    #[sea_orm(column_type = "String(StringLen::N(16))")]
    pub storage: String,
    // 存储参数 JSON
    #[sea_orm(column_type = "Json")]
    pub config: Json,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub master: String,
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

pub mod file_record {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "file")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i64,
    pub config_id: i32,
    #[sea_orm(column_type = "String(StringLen::N(255))")]
    pub name: String,
    #[sea_orm(column_type = "String(StringLen::N(512))")]
    pub path: String,
    #[sea_orm(column_type = "String(StringLen::N(1024))")]
    pub url: String,
    #[sea_orm(column_type = "String(StringLen::N(128))")]
    pub r#type: String,
    pub size: i32,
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
