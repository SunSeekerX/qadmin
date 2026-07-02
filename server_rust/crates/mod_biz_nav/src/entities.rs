// 导航业务模块实体定义
// 对标 NestJS: server/src/modules_biz/nav/nav.entities.ts
// biz_nav_category / biz_nav_website 全局共享（无 tenant_id）

use sea_orm::entity::prelude::*;
use serde::{Deserialize, Serialize};

// ========== biz_nav_category ==========
pub mod biz_nav_category {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "biz_nav_category")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i32,
    #[sea_orm(column_type = "String(StringLen::N(50))")]
    pub name: String,
    pub sort: i32,
    // version 由 DB 维护，序列化时隐藏（对齐 NestJS VersionColumn select:false）
    // BaseFields
    pub create_time: DateTime,
    pub update_time: DateTime,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub create_by: String,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub update_by: String,
    #[sea_orm(column_type = "String(StringLen::N(255))")]
    pub remark: String,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}

// ========== biz_nav_website ==========
pub mod biz_nav_website {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "biz_nav_website")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i32,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub name: String,
    #[sea_orm(column_type = "String(StringLen::N(200))")]
    pub description: String,
    #[sea_orm(column_type = "String(StringLen::N(255))")]
    pub url: String,
    #[sea_orm(column_type = "String(StringLen::N(7))", nullable)]
    pub color: Option<String>,
    pub sort: i32,
    // FK 列在 DB 中字面量为 categoryId（驼峰），显式声明列名
    #[sea_orm(column_name = "categoryId")]
    pub category_id: i32,
    // BaseFields
    pub create_time: DateTime,
    pub update_time: DateTime,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub create_by: String,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub update_by: String,
    #[sea_orm(column_type = "String(StringLen::N(255))")]
    pub remark: String,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}
