use axum::Json;
use axum::http::StatusCode;
use axum::response::{IntoResponse, Response};
use serde_json::json;
use thiserror::Error;

#[derive(Debug, Error)]
pub enum AppError {
  #[error("{0}")]
  Unauthorized(String),

  #[error("{0}")]
  Forbidden(String),

  #[error("{0}")]
  NotFound(String),

  #[error("{0}")]
  BadRequest(String),

  #[error("{0}")]
  Validation(String),

  #[error("{0}")]
  Database(String),

  #[error("{0}")]
  Cache(String),

  #[error("{0}")]
  Internal(String),

  #[error("{0}")]
  ServiceUnavailable(String),

  #[error("{0}")]
  NotImplemented(String),

  // 业务异常：携带语义码与渲染参数，msg 延迟到 into_response（task_local lang 上下文已建立）渲染
  // 对齐 NestJS bizError()：信封带 errCode 语义码，code/HTTP 状态按 error_code 注册表
  #[error("biz:{code}")]
  Biz {
    code: &'static str,
    args: Option<Vec<(&'static str, String)>>,
  },
}

#[derive(Clone,Debug)]
pub struct ErrorDiagnostic {pub message:String,pub stack:String}
impl IntoResponse for AppError {
  fn into_response(self) -> Response {
    let diagnostic=ErrorDiagnostic{message:self.to_string(),stack:if matches!(&self,Self::Database(_)|Self::Cache(_)|Self::Internal(_)){std::backtrace::Backtrace::force_capture().to_string()}else{String::new()}};
    // Biz 单独处理：渲染带 errCode 语义码的信封（对齐 NestJS bizError + AllExceptionsFilter）
    if let AppError::Biz { code, args } = &self {
      let args_ref: Option<Vec<(&str, String)>> =
        args.as_ref().map(|v| v.iter().map(|(k, val)| (*k, val.clone())).collect());
      let (status_code, msg) =
        crate::i18n::render_biz(code, args_ref.as_deref());
      // status: 401 → HTTP 200 / body 401；0 → HTTP 200 / body 500；其余 → body=status, HTTP 按语义
      let (http, body_code) = match status_code {
        401 => (StatusCode::OK, 401),
        0 => (StatusCode::OK, 500),
        403 => (StatusCode::OK, 403),
        400 => (StatusCode::OK, 400),
        404 => (StatusCode::OK, 404),
        other => (StatusCode::OK, other),
      };
      let body = Json(json!({ "code": body_code, "msg": msg, "errCode": code }));
      let mut response=(http, body).into_response();response.extensions_mut().insert(diagnostic);return response;
    }

    let (status, code, message) = match &self {
      AppError::Unauthorized(msg) => (StatusCode::OK, 401, msg.clone()),
      AppError::Forbidden(msg) => (StatusCode::OK, 403, msg.clone()),
      AppError::NotFound(msg) => (StatusCode::OK, 404, msg.clone()),
      AppError::BadRequest(msg) => (StatusCode::OK, 500, msg.clone()),
      AppError::Validation(msg) => (StatusCode::BAD_REQUEST, 400, msg.clone()),
      AppError::Database(msg) => {
        eprintln!("[AppError] 数据库错误: {}", msg);
        tracing::error!("数据库错误: {}", msg);
        (StatusCode::OK, 500, "服务器内部错误".to_string())
      }
      AppError::Cache(msg) => {
        eprintln!("[AppError] 缓存错误: {}", msg);
        tracing::error!("缓存错误: {}", msg);
        (StatusCode::OK, 500, "缓存服务错误".to_string())
      }
      AppError::Internal(msg) => {
        eprintln!("[AppError] 内部错误: {}", msg);
        tracing::error!("内部错误: {}", msg);
        (StatusCode::OK, 500, "服务器内部错误".to_string())
      }
      AppError::ServiceUnavailable(msg) => {
        (StatusCode::SERVICE_UNAVAILABLE, 503, msg.clone())
      }
      AppError::NotImplemented(msg) => (StatusCode::OK, 501, msg.clone()),
      AppError::Biz { .. } => unreachable!("Biz 已在上方处理"),
    };

    let body = match &self {
      AppError::Validation(_) => {
        Json(json!({ "code": code, "msg": message, "errCode": "VALIDATION_FAILED" }))
      }
      _ => Json(json!({ "code": code, "msg": message })),
    };
    let mut response=(status, body).into_response();response.extensions_mut().insert(diagnostic);response
  }
}

pub type AppResult<T> = Result<T, AppError>;

// 便捷转换：把任意 Error 转为 AppError::Database
pub trait IntoDatabaseError<T> {
  fn db_err(self) -> AppResult<T>;
}

impl<T, E: std::fmt::Display> IntoDatabaseError<T> for Result<T, E> {
  fn db_err(self) -> AppResult<T> {
    self.map_err(|e| AppError::Database(e.to_string()))
  }
}

// 便捷转换：把任意 Error 转为 AppError::Cache
pub trait IntoCacheError<T> {
  fn cache_err(self) -> AppResult<T>;
}

impl<T, E: std::fmt::Display> IntoCacheError<T> for Result<T, E> {
  fn cache_err(self) -> AppResult<T> {
    self.map_err(|e| AppError::Cache(e.to_string()))
  }
}
