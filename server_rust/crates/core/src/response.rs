use axum::Json;
use axum::http::StatusCode;
use axum::response::{IntoResponse, Response};
use serde::Serialize;

// POST 成功标记，中间件检测到后将 HTTP 200 改为 201
#[derive(Clone)]
pub struct SuccessMarker;

// 统一响应结构 - 兼容若依前端
// 所有数据包装在 data 字段中: { code: 200, msg: "...", data: { ... } }
#[derive(Debug, Serialize)]
pub struct ApiResponse<T: Serialize> {
  pub code: i32,
  pub msg: String,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub data: Option<T>,
  #[serde(skip)]
  pub http_status: Option<StatusCode>,
}

impl<T: Serialize> ApiResponse<T> {
  pub fn success(data: T) -> Self {
    Self {
      code: 200,
      msg: "操作成功".to_string(),
      data: Some(data),
      http_status: None,
    }
  }

  pub fn success_with_msg(data: T, msg: impl Into<String>) -> Self {
    Self {
      code: 200,
      msg: msg.into(),
      data: Some(data),
      http_status: None,
    }
  }

  pub fn created(data: T) -> Self {
    Self {
      code: 200,
      msg: "操作成功".to_string(),
      data: Some(data),
      http_status: Some(StatusCode::CREATED),
    }
  }
}

impl ApiResponse<()> {
  pub fn ok() -> Self {
    Self {
      code: 200,
      msg: "操作成功".to_string(),
      data: None,
      http_status: None,
    }
  }

  pub fn ok_created() -> Self {
    Self {
      code: 200,
      msg: "操作成功".to_string(),
      data: None,
      http_status: Some(StatusCode::CREATED),
    }
  }

  pub fn error(code: i32, msg: impl Into<String>) -> Self {
    Self {
      code,
      msg: msg.into(),
      data: None,
      http_status: None,
    }
  }
}

impl<T: Serialize> IntoResponse for ApiResponse<T> {
  fn into_response(self) -> Response {
    let diagnostic=if self.code>=400{Some(crate::error::ErrorDiagnostic{message:self.msg.clone(),stack:if self.code>=500{std::backtrace::Backtrace::force_capture().to_string()}else{String::new()}})}else{None};
    let status = self.http_status.unwrap_or(StatusCode::OK);
    let is_success = self.code == 200;
    let mut resp = (status, Json(self)).into_response();
    if let Some(diagnostic)=diagnostic{resp.extensions_mut().insert(diagnostic);}
    if is_success {
      resp.extensions_mut().insert(SuccessMarker);
    }
    resp
  }
}

// 分页响应（嵌入 ApiResponse 的 data 里）
// 输出: { code: 200, msg: "...", data: { rows: [...], total: 100 } }
#[derive(Debug, Serialize)]
pub struct PageData<T: Serialize> {
  pub rows: Vec<T>,
  pub total: u64,
}

impl<T: Serialize> PageData<T> {
  pub fn new(rows: Vec<T>, total: u64) -> Self {
    Self { rows, total }
  }
}
