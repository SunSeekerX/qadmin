// 上传文件校验，对齐 NestJS upload.controller.ts 的 uploadFileFilter + UPLOAD_MAX_FILE_SIZE
// 扩展名白名单（图片 + 常见文档），显式挡 .html/.svg/.js/可执行等（同源静态托管下可被利用做 XSS/钓鱼）

use crate::error::{AppError, AppResult};

// 单文件大小上限 20MB
pub const MAX_UPLOAD_SIZE: usize = 20 * 1024 * 1024;

// uploads 多文件数量上限
pub const MAX_UPLOAD_FILES: usize = 20;

const ALLOWED_EXTS: &[&str] = &[
  "jpg", "jpeg", "png", "gif", "webp", "bmp", "ico", "pdf", "doc", "docx", "xls", "xlsx", "ppt",
  "pptx", "csv", "txt", "zip",
];

// 取文件名扩展名（小写，无点）
fn ext_of(filename: &str) -> String {
  match filename.rfind('.') {
    Some(dot) => filename[dot + 1..].to_lowercase(),
    None => String::new(),
  }
}

// 扩展名白名单校验：非白名单（含无扩展名）一律拒绝
pub fn assert_upload_allowed(filename: &str) -> AppResult<()> {
  let ext = ext_of(filename);
  if ALLOWED_EXTS.contains(&ext.as_str()) {
    Ok(())
  } else {
    let label = if ext.is_empty() {
      "无扩展名".to_string()
    } else {
      format!(".{ext}")
    };
    Err(AppError::BadRequest(format!("不支持的上传文件类型: {label}")))
  }
}

// 单文件大小校验
pub fn assert_upload_size(len: usize) -> AppResult<()> {
  if len > MAX_UPLOAD_SIZE {
    Err(AppError::BadRequest("文件大小超过 20MB 限制".into()))
  } else {
    Ok(())
  }
}
