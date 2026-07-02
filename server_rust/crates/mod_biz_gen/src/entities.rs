// 代码生成实体：gen_table / gen_table_column，对齐 NestJS GenTable / GenTableColumn
use sea_orm::entity::prelude::*;
use serde::{Deserialize, Serialize};

pub mod gen_table {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "gen_table")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub table_id: i64,
    #[sea_orm(column_type = "String(StringLen::N(200))")]
    pub table_name: String,
    #[sea_orm(column_type = "String(StringLen::N(500))")]
    pub table_comment: String,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub class_name: String,
    #[sea_orm(column_type = "String(StringLen::N(200))")]
    pub tpl_category: String,
    #[sea_orm(column_type = "String(StringLen::N(200))")]
    pub package_name: String,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub module_name: String,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub business_name: String,
    #[sea_orm(column_type = "String(StringLen::N(50))")]
    pub function_name: String,
    #[sea_orm(column_type = "String(StringLen::N(50))")]
    pub function_author: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub gen_type: String,
    #[sea_orm(column_type = "String(StringLen::N(200))")]
    pub gen_path: String,
    pub parent_menu_id: Option<i64>,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub tree_code: String,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub tree_parent_code: String,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub tree_name: String,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub sub_table_name: String,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub sub_table_fk_name: String,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    #[serde(default)]
    pub create_by: String,
    pub create_time: Option<DateTime>,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    #[serde(default)]
    pub update_by: String,
    pub update_time: Option<DateTime>,
    #[sea_orm(column_type = "String(StringLen::N(255))")]
    #[serde(default)]
    pub remark: String,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}
  impl ActiveModelBehavior for ActiveModel {}
}

pub mod gen_table_column {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "gen_table_column")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub column_id: i64,
    pub table_id: i64,
    #[sea_orm(column_type = "String(StringLen::N(200))")]
    pub column_name: String,
    #[sea_orm(column_type = "String(StringLen::N(500))")]
    pub column_comment: String,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub column_type: String,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub java_type: String,
    #[sea_orm(column_type = "String(StringLen::N(200))")]
    pub java_field: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub is_pk: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub is_increment: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub is_required: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub is_insert: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub is_edit: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub is_list: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub is_query: String,
    #[sea_orm(column_type = "String(StringLen::N(200))")]
    pub query_type: String,
    #[sea_orm(column_type = "String(StringLen::N(200))")]
    pub html_type: String,
    #[sea_orm(column_type = "String(StringLen::N(200))")]
    pub dict_type: String,
    pub sort: i32,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    #[serde(default)]
    pub create_by: String,
    pub create_time: Option<DateTime>,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    #[serde(default)]
    pub update_by: String,
    pub update_time: Option<DateTime>,
    #[sea_orm(column_type = "String(StringLen::N(255))")]
    #[serde(default)]
    pub remark: String,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}
  impl ActiveModelBehavior for ActiveModel {}
}
