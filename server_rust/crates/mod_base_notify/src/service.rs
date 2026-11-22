use std::sync::LazyLock;

use regex::Regex;
use sea_orm::*;
use serde_json::Value;

use qadmin_core::app_events::{emit_notify, NotifyPayload};
use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::redis_keys;
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;
use fred::prelude::*;

use crate::entities::{notify_message, notify_template};
use crate::TemplateBody;

static PLACEHOLDER_RE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\{(\w+)\}").unwrap());

// 模板渲染，{key} 替换为 params[key]，缺失保留占位
fn render(content: &str, params: Option<&Value>) -> String {
  let Some(obj) = params.and_then(|v| v.as_object()) else {
    return content.to_string();
  };
  PLACEHOLDER_RE
    .replace_all(content, |caps: &regex::Captures| {
      let key = &caps[1];
      match obj.get(key) {
        Some(Value::String(s)) => s.clone(),
        Some(v) => v.to_string(),
        None => format!("{{{key}}}"),
      }
    })
    .into_owned()
}

pub struct NotifyService;

impl NotifyService {
  pub async fn user_name(state: &AppState, user_id: i64) -> String {
    state
      .redis
      .get::<Option<String>, _>(&redis_keys::admin_name(user_id))
      .await
      .unwrap_or(None)
      .unwrap_or_else(|| "admin".to_string())
  }

  // 按模板编码向单个用户发站内信
  pub async fn send(state: &AppState, code: &str, user_id: i64, params: Option<&Value>) -> AppResult<()> {
    let tpl = notify_template::Entity::find()
      .filter(notify_template::Column::Code.eq(code))
      .filter(notify_template::Column::Status.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest(format!("通知模板[{code}]不存在或已停用")))?;
    let content = render(&tpl.content, params);
    let now = time_utils::now_utc();
    let msg = notify_message::ActiveModel {
      user_id: Set(user_id as i32),
      template_id: Set(tpl.id as i32),
      template_code: Set(code.to_string()),
      template_nickname: Set(tpl.nickname.clone()),
      template_content: Set(content.clone()),
      template_type: Set(tpl.r#type.clone()),
      read_status: Set("0".into()),
      create_time: Set(now),
      update_time: Set(now),
      create_by: Set(String::new()),
      update_by: Set(String::new()),
      remark: Set(Some(String::new())),
      ..Default::default()
    };
    notify_message::Entity::insert(msg).exec(&state.db_admin).await.db_err()?;
    emit_notify(NotifyPayload { user_id, content });
    Ok(())
  }

  // 批量向多个用户发同一模板，对齐 NestJS / Go 的 sendBatch
  pub async fn send_batch(state: &AppState, code: &str, user_id_arr: &[i64], params: Option<&Value>) -> AppResult<()> {
    if user_id_arr.is_empty() {
      return Ok(());
    }
    let tpl = notify_template::Entity::find()
      .filter(notify_template::Column::Code.eq(code))
      .filter(notify_template::Column::Status.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest(format!("通知模板[{code}]不存在或已停用")))?;
    let content = render(&tpl.content, params);
    let now = time_utils::now_utc();
    let rows: Vec<notify_message::ActiveModel> = user_id_arr
      .iter()
      .map(|user_id| notify_message::ActiveModel {
        user_id: Set(*user_id as i32),
        template_id: Set(tpl.id as i32),
        template_code: Set(code.to_string()),
        template_nickname: Set(tpl.nickname.clone()),
        template_content: Set(content.clone()),
        template_type: Set(tpl.r#type.clone()),
        read_status: Set("0".into()),
        create_time: Set(now),
        update_time: Set(now),
        create_by: Set(String::new()),
        update_by: Set(String::new()),
        remark: Set(Some(String::new())),
        ..Default::default()
      })
      .collect();
    notify_message::Entity::insert_many(rows).exec(&state.db_admin).await.db_err()?;
    for user_id in user_id_arr {
      emit_notify(NotifyPayload { user_id: *user_id, content: content.clone() });
    }
    Ok(())
  }

  pub async fn template_list(state: &AppState, name: Option<&str>, code: Option<&str>, status: Option<&str>, offset: u64, limit: u64) -> AppResult<(Vec<notify_template::Model>, u64)> {
    let mut q = notify_template::Entity::find();
    if let Some(n) = name.filter(|s| !s.is_empty()) {
      q = q.filter(notify_template::Column::Name.contains(n));
    }
    if let Some(c) = code.filter(|s| !s.is_empty()) {
      q = q.filter(notify_template::Column::Code.contains(c));
    }
    if let Some(s) = status.filter(|s| !s.is_empty()) {
      q = q.filter(notify_template::Column::Status.eq(s));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q.order_by_asc(notify_template::Column::CreateTime).offset(Some(offset)).limit(Some(limit)).all(&state.db_admin).await.db_err()?;
    Ok((rows, total))
  }

  pub async fn find_template(state: &AppState, id: i64) -> AppResult<Option<notify_template::Model>> {
    notify_template::Entity::find_by_id(id).one(&state.db_admin).await.db_err()
  }

  pub async fn add_template(state: &AppState, b: TemplateBody, operator: &str) -> AppResult<()> {
    let exist = notify_template::Entity::find().filter(notify_template::Column::Code.eq(&b.code)).one(&state.db_admin).await.db_err()?;
    if exist.is_some() {
      return Err(AppError::BadRequest("模板编码已存在".into()));
    }
    let now = time_utils::now_utc();
    let model = notify_template::ActiveModel {
      name: Set(b.name.unwrap_or_default()),
      code: Set(b.code),
      nickname: Set(b.nickname.unwrap_or_default()),
      content: Set(b.content.unwrap_or_default()),
      r#type: Set(b.r#type.unwrap_or_else(|| "system".into())),
      status: Set(b.status.unwrap_or_else(|| "0".into())),
      create_by: Set(operator.to_string()),
      update_by: Set(operator.to_string()),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(Some(String::new())),
      ..Default::default()
    };
    notify_template::Entity::insert(model).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn update_template(state: &AppState, b: TemplateBody, operator: &str) -> AppResult<()> {
    let id = b.id.ok_or_else(|| AppError::BadRequest("id 必填".into()))?;
    let exist = Self::find_template(state, id).await?.ok_or_else(|| AppError::BadRequest("模板不存在".into()))?;
    let mut active: notify_template::ActiveModel = exist.into();
    if let Some(v) = b.name { active.name = Set(v); }
    active.code = Set(b.code);
    if let Some(v) = b.nickname { active.nickname = Set(v); }
    if let Some(v) = b.content { active.content = Set(v); }
    if let Some(v) = b.r#type { active.r#type = Set(v); }
    if let Some(v) = b.status { active.status = Set(v); }
    active.update_by = Set(operator.to_string());
    active.update_time = Set(time_utils::now_utc());
    active.update(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn delete_template(state: &AppState, ids: Vec<i64>) -> AppResult<()> {
    notify_template::Entity::delete_many().filter(notify_template::Column::Id.is_in(ids)).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }

  // ========== 我的消息 ==========

  pub async fn my_list(state: &AppState, user_id: i64, read_status: Option<&str>, offset: u64, limit: u64) -> AppResult<(Vec<notify_message::Model>, u64)> {
    let mut q = notify_message::Entity::find().filter(notify_message::Column::UserId.eq(user_id as i32));
    if let Some(rs) = read_status.filter(|s| !s.is_empty()) {
      q = q.filter(notify_message::Column::ReadStatus.eq(rs));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q.order_by_desc(notify_message::Column::Id).offset(Some(offset)).limit(Some(limit)).all(&state.db_admin).await.db_err()?;
    Ok((rows, total))
  }

  pub async fn unread_count(state: &AppState, user_id: i64) -> AppResult<u64> {
    notify_message::Entity::find()
      .filter(notify_message::Column::UserId.eq(user_id as i32))
      .filter(notify_message::Column::ReadStatus.eq("0"))
      .count(&state.db_admin)
      .await
      .db_err()
  }

  pub async fn mark_read(state: &AppState, user_id: i64, ids: Vec<i64>) -> AppResult<()> {
    let now = time_utils::now_utc();
    notify_message::Entity::update_many()
      .col_expr(notify_message::Column::ReadStatus, sea_orm::sea_query::Expr::value("1"))
      .col_expr(notify_message::Column::ReadTime, sea_orm::sea_query::Expr::value(now))
      .col_expr(notify_message::Column::UpdateTime, sea_orm::sea_query::Expr::value(now))
      .filter(notify_message::Column::Id.is_in(ids))
      .filter(notify_message::Column::UserId.eq(user_id as i32))
      .filter(notify_message::Column::ReadStatus.eq("0"))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  pub async fn mark_all_read(state: &AppState, user_id: i64) -> AppResult<()> {
    let now = time_utils::now_utc();
    notify_message::Entity::update_many()
      .col_expr(notify_message::Column::ReadStatus, sea_orm::sea_query::Expr::value("1"))
      .col_expr(notify_message::Column::ReadTime, sea_orm::sea_query::Expr::value(now))
      .col_expr(notify_message::Column::UpdateTime, sea_orm::sea_query::Expr::value(now))
      .filter(notify_message::Column::UserId.eq(user_id as i32))
      .filter(notify_message::Column::ReadStatus.eq("0"))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  pub async fn delete_message(state: &AppState, user_id: i64, ids: Vec<i64>) -> AppResult<()> {
    notify_message::Entity::delete_many()
      .filter(notify_message::Column::Id.is_in(ids))
      .filter(notify_message::Column::UserId.eq(user_id as i32))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }
}
