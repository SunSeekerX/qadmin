// 系统模块实体定义
// 对标 NestJS: server/src/modules/sys.entities.ts

use sea_orm::entity::prelude::*;
use serde::{Deserialize, Serialize};

// ========== sys_user ==========
pub mod sys_user {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_user")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub user_id: i64,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub user_name: String,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub nick_name: String,
    #[sea_orm(column_type = "String(StringLen::N(2))", nullable)]
    pub user_type: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(50))", nullable)]
    pub email: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(11))", nullable)]
    pub phonenumber: Option<String>,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub sex: String,
    #[sea_orm(column_type = "String(StringLen::N(100))", nullable)]
    pub avatar: Option<String>,
    #[serde(skip_serializing)]
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub password: String,
    #[serde(skip_serializing)]
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub salt: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub del_flag: String,
    #[sea_orm(column_type = "String(StringLen::N(128))", nullable)]
    pub login_ip: Option<String>,
    pub login_date: Option<DateTime>,
    pub allow_multi_session: Option<i8>,
    #[sea_orm(column_name = "dept_dept_id")]
    pub dept_id: Option<i32>,
    // 多租户隔离列
    #[sea_orm(default_value = 0)]
    pub tenant_id: i32,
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

// ========== sys_role ==========
pub mod sys_role {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_role")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub role_id: i64,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub role_name: String,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub role_key: String,
    pub role_sort: i32,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub data_scope: String,
    pub menu_check_strictly: Option<bool>,
    pub dept_check_strictly: Option<bool>,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub del_flag: String,
    // 租户编号（隔离列），对齐 NestJS SysRole.tenantId
    pub tenant_id: i32,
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

// ========== sys_menu ==========
pub mod sys_menu {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_menu")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub menu_id: i64,
    #[sea_orm(column_type = "String(StringLen::N(50))")]
    pub menu_name: String,
    #[sea_orm(column_name = "parent_menu_id")]
    pub parent_id: Option<i64>,
    pub order_num: i32,
    #[sea_orm(column_type = "String(StringLen::N(200))", nullable)]
    pub path: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(255))", nullable)]
    pub component: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(255))", nullable)]
    pub query: Option<String>,
    pub is_frame: i32,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub is_cache: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub menu_type: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub visible: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
    #[sea_orm(column_type = "String(StringLen::N(100))", nullable)]
    pub perms: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(100))", nullable)]
    pub icon: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(255))")]
    pub mpath: String,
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

// ========== sys_dept ==========
pub mod sys_dept {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_dept")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub dept_id: i64,
    #[sea_orm(column_name = "parent_dept_id")]
    pub parent_id: Option<i64>,
    #[sea_orm(column_type = "String(StringLen::N(255))", default_value = "")]
    pub mpath: String,
    #[sea_orm(column_type = "String(StringLen::N(50))")]
    pub dept_name: String,
    pub order_num: i32,
    #[sea_orm(column_type = "String(StringLen::N(20))", nullable)]
    pub leader: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(11))", nullable)]
    pub phone: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(50))", nullable)]
    pub email: Option<String>,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub del_flag: String,
    // 租户编号（隔离列），对齐 NestJS SysDept.tenantId
    pub tenant_id: i32,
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

// ========== sys_post ==========
pub mod sys_post {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_post")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub post_id: i64,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub post_code: String,
    #[sea_orm(column_type = "String(StringLen::N(50))")]
    pub post_name: String,
    pub post_sort: i32,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
    // 租户编号（隔离列），对齐 NestJS SysPost.tenantId
    pub tenant_id: i32,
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

// ========== sys_dict_type ==========
pub mod sys_dict_type {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_dict_type")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub dict_id: i64,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub dict_name: String,
    #[sea_orm(column_type = "String(StringLen::N(100))", unique)]
    pub dict_type: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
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

// ========== sys_dict_data ==========
pub mod sys_dict_data {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_dict_data")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key, column_name = "dict_data")]
    pub dict_code: i64,
    #[sea_orm(column_name = "dict_type_dict_id", nullable)]
    pub dict_type_id: Option<i32>,
    // 前端契约字段，JOIN 填充或前端传入，不映射 DB 列（对齐 Go gorm:"-"）
    #[sea_orm(ignore)]
    #[serde(default)]
    pub dict_type: String,
    pub dict_sort: Option<i32>,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub dict_label: String,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub dict_value: String,
    #[sea_orm(column_type = "String(StringLen::N(100))", nullable)]
    pub css_class: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(100))", nullable)]
    pub list_class: Option<String>,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub is_default: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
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

// ========== sys_notice ==========
pub mod sys_notice {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_notice")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub notice_id: i64,
    #[sea_orm(column_type = "String(StringLen::N(50))")]
    pub notice_title: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub notice_type: String,
    #[sea_orm(column_type = "Text", nullable)]
    pub notice_content: Option<String>,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
    // 租户编号（隔离列），对齐 NestJS SysNotice.tenantId
    pub tenant_id: i32,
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

// ========== sys_config ==========
pub mod sys_config {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_config")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub config_id: i64,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub config_name: String,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub config_key: String,
    #[sea_orm(column_type = "String(StringLen::N(500))")]
    pub config_value: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub config_type: String,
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

// ========== sys_user_role ==========
pub mod sys_user_role {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_user_role")]
  pub struct Model {
    #[sea_orm(primary_key, auto_increment = false)]
    pub user_id: i64,
    #[sea_orm(primary_key, auto_increment = false)]
    pub role_id: i64,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}

// ========== sys_user_post ==========
pub mod sys_user_post {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_user_post")]
  pub struct Model {
    #[sea_orm(primary_key, auto_increment = false)]
    pub user_id: i64,
    #[sea_orm(primary_key, auto_increment = false)]
    pub post_id: i64,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}

// ========== sys_role_menu ==========
pub mod sys_role_menu {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_role_menu")]
  pub struct Model {
    #[sea_orm(primary_key, auto_increment = false)]
    pub role_id: i64,
    #[sea_orm(primary_key, auto_increment = false)]
    pub menu_id: i64,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}

// ========== sys_role_dept ==========
pub mod sys_role_dept {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_role_dept")]
  pub struct Model {
    #[sea_orm(primary_key, auto_increment = false)]
    pub role_id: i64,
    #[sea_orm(primary_key, auto_increment = false)]
    pub dept_id: i64,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}

// ========== sys_ui_pref ==========
// 后台用户界面偏好（分页挡位记忆），一行一个用户；user_id 唯一，只按当前登录用户读写
pub mod sys_ui_pref {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sys_ui_pref")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i32,
    pub user_id: i32,
    #[sea_orm(column_type = "Text", nullable)]
    pub pagination: Option<String>,
    pub create_time: DateTime,
    pub update_time: DateTime,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}
