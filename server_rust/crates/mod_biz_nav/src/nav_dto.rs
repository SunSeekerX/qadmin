use serde::Deserialize;
use validator::Validate;

use qadmin_core::pagination::PaginationParams;

fn validate_http_url(url: &str) -> Result<(), validator::ValidationError> {
  if let Ok(parsed) = url::Url::parse(url) {
    match parsed.scheme() {
      "http" | "https" => Ok(()),
      _ => Err(validator::ValidationError::new("url_protocol")),
    }
  } else {
    Err(validator::ValidationError::new("url_invalid"))
  }
}

fn validate_color_hex(color: &str) -> Result<(), validator::ValidationError> {
  if color.len() == 7 && color.starts_with('#') && color[1..].chars().all(|c| c.is_ascii_hexdigit()) {
    Ok(())
  } else {
    Err(validator::ValidationError::new("color_invalid"))
  }
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct CategoryListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub name: Option<String>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct WebsiteListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub name: Option<String>,
  pub url: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateCategoryBody {
  #[validate(length(min = 2, max = 50, message = "分类名称长度必须在2-50个字符之间"))]
  pub name: String,
  pub sort: Option<i32>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdateCategoryBody {
  #[validate(length(min = 2, max = 50, message = "分类名称长度必须在2-50个字符之间"))]
  pub name: Option<String>,
  pub sort: Option<i32>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateWebsiteBody {
  #[validate(length(min = 2, max = 100, message = "网站名称长度必须在2-100个字符之间"))]
  pub name: String,
  #[validate(length(min = 2, max = 200, message = "网站描述长度必须在2-200个字符之间"))]
  pub description: Option<String>,
  #[validate(length(min = 1, message = "URL不能为空"))]
  #[validate(custom(function = "validate_http_url", message = "请输入有效的URL地址"))]
  pub url: String,
  #[validate(custom(function = "validate_color_hex", message = "颜色代码格式必须为#RRGGBB"))]
  pub color: Option<String>,
  pub sort: Option<i32>,
  pub category_id: i32,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdateWebsiteBody {
  #[validate(length(min = 2, max = 100, message = "网站名称长度必须在2-100个字符之间"))]
  pub name: Option<String>,
  #[validate(length(max = 200, message = "网站描述长度必须在2-200个字符之间"))]
  pub description: Option<String>,
  #[validate(custom(function = "validate_http_url", message = "请输入有效的URL地址"))]
  pub url: Option<String>,
  #[validate(custom(function = "validate_color_hex", message = "颜色代码格式必须为#RRGGBB"))]
  pub color: Option<String>,
  pub sort: Option<i32>,
  pub category_id: Option<i32>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct SortBody {
  pub sort: i32,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct UrlQuery {
  pub url: String,
}
