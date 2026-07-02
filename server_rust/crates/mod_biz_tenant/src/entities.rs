// 租户业务模块实体定义
// 对标 NestJS: server/src/modules/system/tenant/entities/*.entity.ts
// 租户表（sys_tenant / sys_tenant_package）；sys_tenant 自身不隔离（@TenantIgnore）

use sea_orm::entity::prelude::*;
use serde::{Deserialize, Serialize};

// 系统内置租户的套餐编号标识（平台超管所在租户 tenant_id=0 亦 package_id=0）
pub const PACKAGE_ID_SYSTEM: i32 = 0;

// ========== sys_tenant ==========
pub mod sys_tenant {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_tenant")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub tenant_id: i32,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub name: String,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub contact_name: String,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub contact_mobile: String,
    #[sea_orm(column_type = "String(StringLen::N(63))", nullable)]
    pub website: Option<String>,
    pub contact_user_id: Option<i32>,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
    pub package_id: i32,
    pub expire_time: Option<DateTime>,
    pub account_count: i32,
    #[serde(skip)]
    #[sea_orm(column_type = "Char(Some(1))")]
    pub del_flag: String,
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

// ========== sys_tenant_package ==========
pub mod sys_tenant_package {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_tenant_package")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub package_id: i32,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub name: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
    // 关联菜单编号 JSON 数组；用 Json 列存取，service 层转 Vec<i32>
    #[sea_orm(column_type = "Json")]
    pub menu_ids: Json,
    #[serde(skip)]
    #[sea_orm(column_type = "Char(Some(1))")]
    pub del_flag: String,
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

// 把 menu_ids Json 解析为 Vec<i32>
pub fn parse_menu_ids(v: &Json) -> Vec<i32> {
  v.as_array()
    .map(|arr| arr.iter().filter_map(|x| x.as_i64().map(|n| n as i32)).collect())
    .unwrap_or_default()
}
