use serde::Deserialize;
use validator::Validate;

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateIsayBody {
  #[validate(length(min = 1, message = "内容不能为空"))]
  pub content: String,
  pub status: Option<String>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct UpdateIsayBody {
  pub id: i32,
  #[validate(length(min = 1, message = "内容不能为空"))]
  pub content: String,
  pub status: Option<String>,
}
