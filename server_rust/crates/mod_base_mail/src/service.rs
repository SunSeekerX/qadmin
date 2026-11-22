// 邮件服务，对齐 NestJS MailService（账号/模板/日志 + 发信）
use std::sync::LazyLock;

use regex::Regex;
use sea_orm::*;
use serde_json::Value;

use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

use crate::entities::{mail_account, mail_log, mail_template};
use crate::sender::{send_mail, SendResult};

static PLACEHOLDER_RE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\{(\w+)\}").unwrap());

// 模板占位替换（对齐 NestJS render）
fn render(content: &str, params: Option<&Value>) -> String {
  let Some(params) = params.and_then(|v| v.as_object()) else {
    return content.to_string();
  };
  PLACEHOLDER_RE
    .replace_all(content, |caps: &regex::Captures| {
      let key = &caps[1];
      match params.get(key) {
        Some(Value::String(s)) => s.clone(),
        Some(v) => v.to_string(),
        None => format!("{{{key}}}"),
      }
    })
    .into_owned()
}

// 是否为掩码占位或空（编辑账号时不覆盖真实密码），对齐 NestJS isMaskedOrEmpty
fn is_masked_or_empty(s: &str) -> bool {
  s.is_empty() || s.chars().all(|c| c == '*')
}

pub struct MailService;

impl MailService {
  // 按模板编码发邮件，落发送日志，返回结果
  pub async fn send(state: &AppState, to: &str, template_code: &str, params: Option<&Value>) -> AppResult<SendResult> {
    let template = mail_template::Entity::find()
      .filter(mail_template::Column::Code.eq(template_code))
      .filter(mail_template::Column::Status.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest("邮件模板不存在或已停用".into()))?;
    let account = mail_account::Entity::find_by_id(template.account_id as i64)
      .filter(mail_account::Column::Status.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest("邮箱账号不存在或已停用".into()))?;
    let title = render(&template.title, params);
    let content = render(&template.content, params);
    let result = send_mail(&account, to, &title, &content, &template.nickname).await;
    let mut err = result.error.clone().unwrap_or_default();
    err.truncate(512);
    let log = mail_log::ActiveModel {
      account_id: Set(account.id as i32),
      template_id: Set(template.id as i32),
      template_code: Set(template_code.to_string()),
      to_mail: Set(to.to_string()),
      title: Set(title),
      content: Set(Some(content)),
      send_status: Set(if result.success { "1".into() } else { "2".into() }),
      error_msg: Set(err),
      create_time: Set(time_utils::now_utc()),
      ..Default::default()
    };
    mail_log::Entity::insert(log).exec(&state.db_admin).await.db_err()?;
    Ok(result)
  }

  // ========== 账号 ==========

  pub async fn account_list(state: &AppState, mail: Option<&str>, status: Option<&str>, offset: u64, limit: u64) -> AppResult<(Vec<mail_account::Model>, u64)> {
    let mut q = mail_account::Entity::find();
    if let Some(m) = mail.filter(|s| !s.is_empty()) {
      q = q.filter(mail_account::Column::Mail.contains(m));
    }
    if let Some(s) = status.filter(|s| !s.is_empty()) {
      q = q.filter(mail_account::Column::Status.eq(s));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q.order_by_asc(mail_account::Column::CreateTime).offset(Some(offset)).limit(Some(limit)).all(&state.db_admin).await.db_err()?;
    Ok((rows, total))
  }

  pub async fn account_enabled_list(state: &AppState) -> AppResult<Vec<Value>> {
    let rows = mail_account::Entity::find()
      .filter(mail_account::Column::Status.eq("0"))
      .order_by_asc(mail_account::Column::CreateTime)
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok(rows.into_iter().map(|a| serde_json::json!({"id": a.id, "name": a.name, "mail": a.mail})).collect())
  }

  pub async fn find_account(state: &AppState, id: i64) -> AppResult<Option<mail_account::Model>> {
    mail_account::Entity::find_by_id(id).one(&state.db_admin).await.db_err()
  }

  pub async fn add_account(state: &AppState, mut model: mail_account::ActiveModel, operator: &str) -> AppResult<()> {
    let now = time_utils::now_utc();
    model.create_by = Set(operator.to_string());
    model.update_by = Set(operator.to_string());
    model.create_time = Set(now);
    model.update_time = Set(now);
    mail_account::Entity::insert(model).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }

  #[allow(clippy::too_many_arguments)]
  pub async fn update_account(state: &AppState, id: i64, name: String, mail: String, username: String, password: String, host: String, port: i32, ssl: String, status: String, operator: &str) -> AppResult<()> {
    let exist = Self::find_account(state, id).await?.ok_or_else(|| AppError::BadRequest("账号不存在".into()))?;
    let final_pwd = if is_masked_or_empty(&password) { exist.password.clone() } else { password };
    let mut active: mail_account::ActiveModel = exist.into();
    active.name = Set(name);
    active.mail = Set(mail);
    active.username = Set(username);
    active.password = Set(final_pwd);
    active.host = Set(host);
    active.port = Set(port);
    active.ssl = Set(ssl);
    active.status = Set(status);
    active.update_by = Set(operator.to_string());
    active.update_time = Set(time_utils::now_utc());
    active.update(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn delete_account(state: &AppState, ids: Vec<i64>) -> AppResult<()> {
    mail_account::Entity::delete_many().filter(mail_account::Column::Id.is_in(ids)).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }

  // ========== 模板 ==========

  pub async fn template_list(state: &AppState, code: Option<&str>, status: Option<&str>, offset: u64, limit: u64) -> AppResult<(Vec<mail_template::Model>, u64)> {
    let mut q = mail_template::Entity::find();
    if let Some(c) = code.filter(|s| !s.is_empty()) {
      q = q.filter(mail_template::Column::Code.contains(c));
    }
    if let Some(s) = status.filter(|s| !s.is_empty()) {
      q = q.filter(mail_template::Column::Status.eq(s));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q.order_by_asc(mail_template::Column::CreateTime).offset(Some(offset)).limit(Some(limit)).all(&state.db_admin).await.db_err()?;
    Ok((rows, total))
  }

  pub async fn find_template(state: &AppState, id: i64) -> AppResult<Option<mail_template::Model>> {
    mail_template::Entity::find_by_id(id).one(&state.db_admin).await.db_err()
  }

  pub async fn add_template(state: &AppState, mut model: mail_template::ActiveModel, code: &str, operator: &str) -> AppResult<()> {
    let exist = mail_template::Entity::find().filter(mail_template::Column::Code.eq(code)).one(&state.db_admin).await.db_err()?;
    if exist.is_some() {
      return Err(AppError::BadRequest("模板编码已存在".into()));
    }
    let now = time_utils::now_utc();
    model.create_by = Set(operator.to_string());
    model.update_by = Set(operator.to_string());
    model.create_time = Set(now);
    model.update_time = Set(now);
    mail_template::Entity::insert(model).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }

  #[allow(clippy::too_many_arguments)]
  pub async fn update_template(state: &AppState, id: i64, code: String, name: String, nickname: String, title: String, content: String, account_id: i32, status: String, operator: &str) -> AppResult<()> {
    let exist = Self::find_template(state, id).await?.ok_or_else(|| AppError::BadRequest("模板不存在".into()))?;
    let mut active: mail_template::ActiveModel = exist.into();
    active.code = Set(code);
    active.name = Set(name);
    active.nickname = Set(nickname);
    active.title = Set(title);
    active.content = Set(content);
    active.account_id = Set(account_id);
    active.status = Set(status);
    active.update_by = Set(operator.to_string());
    active.update_time = Set(time_utils::now_utc());
    active.update(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn delete_template(state: &AppState, ids: Vec<i64>) -> AppResult<()> {
    mail_template::Entity::delete_many().filter(mail_template::Column::Id.is_in(ids)).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }

  // ========== 日志 ==========

  pub async fn log_list(state: &AppState, to_mail: Option<&str>, send_status: Option<&str>, offset: u64, limit: u64) -> AppResult<(Vec<mail_log::Model>, u64)> {
    let mut q = mail_log::Entity::find();
    if let Some(m) = to_mail.filter(|s| !s.is_empty()) {
      q = q.filter(mail_log::Column::ToMail.contains(m));
    }
    if let Some(s) = send_status.filter(|s| !s.is_empty()) {
      q = q.filter(mail_log::Column::SendStatus.eq(s));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q.order_by_desc(mail_log::Column::Id).offset(Some(offset)).limit(Some(limit)).all(&state.db_admin).await.db_err()?;
    Ok((rows, total))
  }
}
