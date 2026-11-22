use serde::Deserialize;
use validator::Validate;

use qadmin_core::pagination::PaginationParams;

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TenantListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub name: Option<String>,
  pub status: Option<String>,
}

// 租户自助注册（公开端点），对齐 NestJS ReqRegisterSysTenantDto
#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct RegisterTenantBody {
  #[validate(length(min = 1, max = 30, message = "租户名长度应为1-30"))]
  pub name: String,
  pub contact_name: Option<String>,
  pub contact_mobile: Option<String>,
  pub username: String,
  pub password: String,
  pub uuid: String,
  pub code: String,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateTenantBody {
  #[validate(length(min = 1, max = 30, message = "租户名长度应为1-30"))]
  pub name: String,
  pub contact_name: Option<String>,
  pub contact_mobile: Option<String>,
  pub website: Option<String>,
  pub status: Option<String>,
  pub package_id: i32,
  pub expire_time: Option<String>,
  #[serde(default)]
  pub account_count: i32,
  pub username: String,
  pub password: String,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdateTenantBody {
  pub tenant_id: i32,
  #[validate(length(min = 1, max = 30, message = "租户名长度应为1-30"))]
  pub name: String,
  pub contact_name: Option<String>,
  pub contact_mobile: Option<String>,
  pub website: Option<String>,
  pub status: Option<String>,
  pub package_id: i32,
  pub expire_time: Option<String>,
  #[serde(default)]
  pub account_count: i32,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct WebsiteQuery {
  pub website: Option<String>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct NameQuery {
  pub name: Option<String>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PackageListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub name: Option<String>,
  pub status: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreatePackageBody {
  #[validate(length(min = 1, max = 30, message = "套餐名长度应为1-30"))]
  pub name: String,
  pub status: Option<String>,
  #[serde(default)]
  pub menu_ids: Vec<i32>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdatePackageBody {
  pub package_id: i32,
  #[validate(length(min = 1, max = 30, message = "套餐名长度应为1-30"))]
  pub name: String,
  pub status: Option<String>,
  #[serde(default)]
  pub menu_ids: Vec<i32>,
}
