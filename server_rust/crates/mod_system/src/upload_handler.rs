use axum::extract::{Multipart, State};
use std::path::PathBuf;

use qadmin_core::error::{AppError, AppResult};
use qadmin_core::response::ApiResponse;
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

#[derive(serde::Serialize)]
#[serde(rename_all = "camelCase")]
pub struct UploadResult {
  pub file_name: String,
  pub originalname: String,
  pub mimetype: String,
}

// POST /common/upload - 单文件上传
pub async fn upload(
  State(state): State<AppState>,
  mut multipart: Multipart,
) -> AppResult<axum::Json<serde_json::Value>> {
  let field = multipart
    .next_field()
    .await
    .map_err(|e| AppError::BadRequest(format!("读取上传文件失败: {e}")))?
    .ok_or_else(|| AppError::BadRequest("未找到上传文件".into()))?;

  let result = save_field(field, &state.config.app.upload_path).await?;
  let UploadResult { file_name, originalname, mimetype } = result;
  Ok(axum::Json(serde_json::json!({
    "code": 200,
    "msg": "操作成功",
    "fileName": file_name,
    "originalname": originalname,
    "mimetype": mimetype,
  })))
}

// POST /common/uploads - 多文件上传
pub async fn uploads(
  State(state): State<AppState>,
  mut multipart: Multipart,
) -> AppResult<ApiResponse<Vec<UploadResult>>> {
  let mut results = Vec::new();
  while let Some(field) = multipart
    .next_field()
    .await
    .map_err(|e| AppError::BadRequest(format!("读取上传文件失败: {e}")))?
  {
    // 文件数量上限 20（对齐 NestJS FilesInterceptor('files', 20)）
    if results.len() >= qadmin_core::upload::MAX_UPLOAD_FILES {
      return Err(AppError::BadRequest("一次最多上传 20 个文件".into()));
    }
    results.push(save_field(field, &state.config.app.upload_path).await?);
  }
  if results.is_empty() {
    return Err(AppError::BadRequest("未找到上传文件".into()));
  }
  Ok(ApiResponse::success(results))
}

pub async fn save_field(field: axum::extract::multipart::Field<'_>, base_dir: &str) -> AppResult<UploadResult> {
  let originalname = field
    .file_name()
    .map(|s| sanitize_filename(s))
    .unwrap_or_else(|| "unknown".to_string());
  let mimetype = field
    .content_type()
    .unwrap_or("application/octet-stream")
    .to_string();

  // 扩展名白名单（对齐 NestJS uploadFileFilter，挡 .html/.svg/.js 等）：基于原始名，无扩展名也拒绝
  qadmin_core::upload::assert_upload_allowed(&originalname)?;

  // 确保文件名有扩展名
  let originalname = ensure_extension(&originalname, &mimetype);

  // 读取文件内容
  let data = field
    .bytes()
    .await
    .map_err(|e| AppError::BadRequest(format!("读取文件内容失败: {e}")))?;
  // 单文件 20MB 限制（对齐 NestJS UPLOAD_MAX_FILE_SIZE）
  qadmin_core::upload::assert_upload_size(data.len())?;

  // 生成存储路径: <base_dir>/YYYY-MM-DD/ (base_dir 来自配置 UPLOAD_PATH，三套后端共用 server_data/shared/uploads)
  let date_str = time_utils::biz_date();
  let upload_dir = PathBuf::from(base_dir).join(&date_str);
  tokio::fs::create_dir_all(&upload_dir)
    .await
    .map_err(|e| AppError::Internal(format!("创建上传目录失败: {e}")))?;

  // 生成唯一文件名: {timestamp}-{random}-{originalname}
  let unique_suffix = format!(
    "{}-{}",
    chrono::Utc::now().timestamp_millis(),
    rand::random::<u32>() % 1_000_000_000,
  );
  let stored_name = format!("{unique_suffix}-{originalname}");
  let file_path = upload_dir.join(&stored_name);

  // 写入文件
  tokio::fs::write(&file_path, &data)
    .await
    .map_err(|e| AppError::Internal(format!("写入文件失败: {e}")))?;

  // 返回相对路径（前端访问用）
  let file_name = format!("/upload/{date_str}/{stored_name}");

  Ok(UploadResult {
    file_name,
    originalname,
    mimetype,
  })
}

// 清理文件名中的路径分隔符，防止路径遍历
fn sanitize_filename(name: &str) -> String {
  // 取最后一段（去掉目录前缀）
  let name = name.rsplit(['/', '\\']).next().unwrap_or(name);
  // 移除控制字符
  name
    .chars()
    .filter(|c| !c.is_control() && *c != '\0')
    .collect()
}

// 如果文件名没有扩展名，从 MIME 类型推断并拼接
fn ensure_extension(name: &str, mimetype: &str) -> String {
  if name.rfind('.').is_some() {
    return name.to_string();
  }
  // 从 MIME subtype 推断扩展名
  let ext = mimetype.split('/').nth(1).unwrap_or("bin");
  // 常见 MIME 映射
  let ext = match ext {
    "jpeg" => "jpg",
    "svg+xml" => "svg",
    "plain" => "txt",
    "javascript" => "js",
    "typescript" => "ts",
    "octet-stream" => "bin",
    other => other,
  };
  format!("{name}.{ext}")
}
