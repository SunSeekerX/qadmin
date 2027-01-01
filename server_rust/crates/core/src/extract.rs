use axum::extract::FromRequestParts;
use axum::http::request::Parts;
use serde::de::DeserializeOwned;

use crate::error::AppError;

// QsQuery: 用 serde_qs 解析 query string，支持 bracket 嵌套语法（params[beginTime]=...）
pub struct QsQuery<T>(pub T);

impl<S, T> FromRequestParts<S> for QsQuery<T>
where
  T: DeserializeOwned,
  S: Send + Sync,
{
  type Rejection = AppError;

  async fn from_request_parts(parts: &mut Parts, _state: &S) -> Result<Self, Self::Rejection> {
    let query = parts.uri.query().unwrap_or("");
    let value: T = serde_qs::from_str(query)
      .map_err(|e| AppError::BadRequest(format!("查询参数解析失败: {e}")))?;
    Ok(QsQuery(value))
  }
}

// QsForm: 用 serde_qs 解析 application/x-www-form-urlencoded body，支持 bracket 嵌套
pub struct QsForm<T>(pub T);

impl<S, T> axum::extract::FromRequest<S> for QsForm<T>
where
  T: DeserializeOwned,
  S: Send + Sync,
{
  type Rejection = AppError;

  async fn from_request(req: axum::http::Request<axum::body::Body>, _state: &S) -> Result<Self, Self::Rejection> {
    let bytes = axum::body::to_bytes(req.into_body(), 1024 * 1024)
      .await
      .map_err(|e| AppError::BadRequest(format!("读取请求体失败: {e}")))?;
    let body_str = std::str::from_utf8(&bytes)
      .map_err(|e| AppError::BadRequest(format!("请求体非 UTF-8: {e}")))?;
    let value: T = serde_qs::from_str(body_str)
      .map_err(|e| AppError::BadRequest(format!("表单参数解析失败: {e}")))?;
    Ok(QsForm(value))
  }
}
