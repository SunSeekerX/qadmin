use serde::{Deserialize, Serialize};
use validator::Validate;

#[derive(Debug, Deserialize, Validate)]
pub struct LoginBody {
  #[validate(length(min = 1, message = "用户名不能为空"))]
  pub username: String,
  #[validate(length(min = 1, message = "密码不能为空"))]
  pub password: String,
  pub code: Option<String>,
  pub uuid: Option<String>,
}

#[derive(Debug, Serialize)]
pub struct LoginResult {
  pub token: String,
}

#[derive(Debug, Serialize)]
pub struct CaptchaResult {
  #[serde(rename = "captchaEnabled")]
  pub captcha_enabled: bool,
  pub uuid: String,
  pub img: String,
}

#[derive(Debug, Serialize)]
pub struct UserInfoResult {
  pub user: serde_json::Value,
  pub roles: Vec<String>,
  pub permissions: Vec<String>,
}

// 路由菜单项（若依前端格式）
#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct RouterVo {
  pub name: String,
  pub path: String,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub component: Option<String>,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub query: Option<String>,
  pub hidden: bool,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub redirect: Option<String>,
  pub always_show: bool,
  pub meta: RouterMetaVo,
  #[serde(skip_serializing_if = "Vec::is_empty")]
  pub children: Vec<RouterVo>,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct RouterMetaVo {
  pub title: String,
  pub icon: String,
  pub no_cache: bool,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub link: Option<String>,
}
