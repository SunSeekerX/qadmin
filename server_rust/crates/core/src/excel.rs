// Excel 导入导出工具
// 依赖: rust_xlsxwriter (生成) + calamine (解析)
// 需告知用户添加到 Cargo.toml

use axum::http::{HeaderValue, header};
use axum::response::{IntoResponse, Response};

// Excel 文件下载响应
pub struct ExcelDownload {
  pub filename: String,
  pub data: Vec<u8>,
}

impl IntoResponse for ExcelDownload {
  fn into_response(self) -> Response {
    let content_type = "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet";
    let disposition = format!("attachment; filename=\"{}\"", self.filename);

    let mut response = axum::body::Body::from(self.data).into_response();
    response.headers_mut().insert(
      header::CONTENT_TYPE,
      HeaderValue::from_str(content_type).unwrap(),
    );
    response.headers_mut().insert(
      header::CONTENT_DISPOSITION,
      HeaderValue::from_str(&disposition).unwrap(),
    );
    response
  }
}

// 生成简单 CSV 格式（降级方案，不依赖外部 crate）
// 如果 rust_xlsxwriter 未安装，可用此方案替代
pub fn write_csv(headers: &[&str], rows: &[Vec<String>]) -> Vec<u8> {
  let mut buf = String::new();
  // BOM for Excel
  buf.push('\u{FEFF}');
  // Header
  buf.push_str(&headers.join(","));
  buf.push('\n');
  // Rows
  for row in rows {
    let escaped: Vec<String> = row
      .iter()
      .map(|cell| {
        if cell.contains(',') || cell.contains('"') || cell.contains('\n') {
          format!("\"{}\"", cell.replace('"', "\"\""))
        } else {
          cell.clone()
        }
      })
      .collect();
    buf.push_str(&escaped.join(","));
    buf.push('\n');
  }
  buf.into_bytes()
}

// CSV 下载响应
pub struct CsvDownload {
  pub filename: String,
  pub data: Vec<u8>,
}

impl IntoResponse for CsvDownload {
  fn into_response(self) -> Response {
    let content_type = "text/csv; charset=utf-8";
    let disposition = format!("attachment; filename=\"{}\"", self.filename);

    let mut response = axum::body::Body::from(self.data).into_response();
    response.headers_mut().insert(
      header::CONTENT_TYPE,
      HeaderValue::from_str(content_type).unwrap(),
    );
    response.headers_mut().insert(
      header::CONTENT_DISPOSITION,
      HeaderValue::from_str(&disposition).unwrap(),
    );
    response
  }
}
