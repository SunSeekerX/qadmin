use sea_orm::*;
use serde_json::Value;

use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::text_utils::{render_template, truncate_utf8};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

use crate::entities::{sms_channel, sms_log, sms_template};
use crate::sender;

fn strip_order_meta(params: &Value) -> Value {
  let Some(obj) = params.as_object() else { return params.clone() };
  let mut cleaned = serde_json::Map::with_capacity(obj.len());
  for (key, value) in obj {
    if key == "__orderedKeys" {
      continue;
    }
    cleaned.insert(key.clone(), value.clone());
  }
  Value::Object(cleaned)
}

pub struct SmsService;

impl SmsService {
  // 按模板编码发短信，落发送日志
  pub async fn send_sms(state: &AppState, mobile: &str, template_code: &str, params: &Value) -> AppResult<serde_json::Value> {
    let tpl = sms_template::Entity::find()
      .filter(sms_template::Column::Code.eq(template_code))
      .filter(sms_template::Column::Status.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest("短信模板不存在或已停用".into()))?;
    let channel = sms_channel::Entity::find_by_id(tpl.channel_id as i64)
      .filter(sms_channel::Column::Status.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest("短信渠道不存在或已停用".into()))?;
    let content = render_template(&tpl.content, Some(params));
    let clean_params = strip_order_meta(params);
    let result = sender::send(&channel, mobile, &content, &tpl.api_template_id, params).await;
    let params_str = if Value::is_null(&clean_params) { None } else { Some(clean_params.to_string()) };
    let err_msg = truncate_utf8(result.error.as_deref().unwrap_or(""), 512).to_string();
    let log = sms_log::ActiveModel {
      channel_id: Set(channel.id as i32),
      template_id: Set(tpl.id as i32),
      template_code: Set(template_code.to_string()),
      mobile: Set(mobile.to_string()),
      content: Set(Some(content)),
      params: Set(params_str),
      send_status: Set(if result.success { "1".into() } else { "2".into() }),
      error_msg: Set(err_msg),
      create_time: Set(time_utils::now_utc()),
      ..Default::default()
    };
    sms_log::Entity::insert(log).exec(&state.db_admin).await.db_err()?;
    Ok(serde_json::json!({ "success": result.success, "error": result.error }))
  }

  // ========== 渠道 ==========

  pub async fn channel_list(state: &AppState, signature: Option<&str>, status: Option<&str>, offset: u64, limit: u64) -> AppResult<(Vec<sms_channel::Model>, u64)> {
    let mut q = sms_channel::Entity::find();
    if let Some(v) = signature.filter(|s| !s.is_empty()) {
      q = q.filter(sms_channel::Column::Signature.contains(v));
    }
    if let Some(v) = status.filter(|s| !s.is_empty()) {
      q = q.filter(sms_channel::Column::Status.eq(v));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q.order_by_asc(sms_channel::Column::CreateTime).offset(Some(offset)).limit(Some(limit)).all(&state.db_admin).await.db_err()?;
    Ok((rows, total))
  }

  pub async fn channel_enabled_list(state: &AppState) -> AppResult<Vec<Value>> {
    let rows = sms_channel::Entity::find()
      .filter(sms_channel::Column::Status.eq("0"))
      .order_by_asc(sms_channel::Column::CreateTime)
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok(rows.into_iter().map(|c| serde_json::json!({ "id": c.id, "signature": c.signature, "code": c.code })).collect())
  }

  pub async fn find_channel(state: &AppState, id: i64) -> AppResult<Option<sms_channel::Model>> {
    sms_channel::Entity::find_by_id(id).one(&state.db_admin).await.db_err()
  }

  pub async fn delete_channel(state: &AppState, ids: Vec<i64>) -> AppResult<()> {
    sms_channel::Entity::delete_many().filter(sms_channel::Column::Id.is_in(ids)).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }

  // ========== 模板 ==========

  pub async fn template_list(state: &AppState, code: Option<&str>, status: Option<&str>, offset: u64, limit: u64) -> AppResult<(Vec<sms_template::Model>, u64)> {
    let mut q = sms_template::Entity::find();
    if let Some(v) = code.filter(|s| !s.is_empty()) {
      q = q.filter(sms_template::Column::Code.contains(v));
    }
    if let Some(v) = status.filter(|s| !s.is_empty()) {
      q = q.filter(sms_template::Column::Status.eq(v));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q.order_by_asc(sms_template::Column::CreateTime).offset(Some(offset)).limit(Some(limit)).all(&state.db_admin).await.db_err()?;
    Ok((rows, total))
  }

  pub async fn find_template(state: &AppState, id: i64) -> AppResult<Option<sms_template::Model>> {
    sms_template::Entity::find_by_id(id).one(&state.db_admin).await.db_err()
  }

  pub async fn template_code_exists(state: &AppState, code: &str) -> AppResult<bool> {
    Ok(sms_template::Entity::find().filter(sms_template::Column::Code.eq(code)).one(&state.db_admin).await.db_err()?.is_some())
  }

  pub async fn delete_template(state: &AppState, ids: Vec<i64>) -> AppResult<()> {
    sms_template::Entity::delete_many().filter(sms_template::Column::Id.is_in(ids)).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }

  // ========== 日志 ==========

  pub async fn log_list(state: &AppState, mobile: Option<&str>, send_status: Option<&str>, offset: u64, limit: u64) -> AppResult<(Vec<sms_log::Model>, u64)> {
    let mut q = sms_log::Entity::find();
    if let Some(v) = mobile.filter(|s| !s.is_empty()) {
      q = q.filter(sms_log::Column::Mobile.contains(v));
    }
    if let Some(v) = send_status.filter(|s| !s.is_empty()) {
      q = q.filter(sms_log::Column::SendStatus.eq(v));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q.order_by_desc(sms_log::Column::Id).offset(Some(offset)).limit(Some(limit)).all(&state.db_admin).await.db_err()?;
    Ok((rows, total))
  }
}
