use sea_orm::*;
use serde_json::{json, Value};

use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

use crate::entities::{file_config, file_record};
use crate::storage;

pub struct FileService;

impl FileService {
  pub async fn get_master_config(state: &AppState) -> AppResult<file_config::Model> {
    file_config::Entity::find()
      .filter(file_config::Column::Master.eq("1"))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest("未配置主文件存储，请先在文件配置中设置主配置".into()))
  }

  // 上传：走主配置，按日期+UUID 生成 key
  pub async fn upload(state: &AppState, original_name: &str, content: &[u8], mime: &str) -> AppResult<file_record::Model> {
    let config = Self::get_master_config(state).await?;
    let ext = original_name.rfind('.').map(|i| &original_name[i..]).unwrap_or("");
    let storage_path = format!("{}/{}{}", time_utils::now_utc().format("%Y/%m/%d"), uuid::Uuid::new_v4(), ext);
    let url = storage::upload(&config.storage, &config.config, &storage_path, content).await?;
    let now = time_utils::now_utc();
    let model = file_record::ActiveModel {
      config_id: Set(config.id as i32),
      name: Set(original_name.to_string()),
      path: Set(storage_path),
      url: Set(url),
      r#type: Set(mime.to_string()),
      size: Set(content.len() as i32),
      create_time: Set(now),
      update_time: Set(now),
      create_by: Set(String::new()),
      update_by: Set(String::new()),
      remark: Set(Some(String::new())),
      ..Default::default()
    };
    let res = file_record::Entity::insert(model).exec(&state.db_admin).await.db_err()?;
    file_record::Entity::find_by_id(res.last_insert_id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::Internal("文件记录写入后读取失败".into()))
  }

  // 下载：取记录对应存储内容
  pub async fn get_content(state: &AppState, id: i64) -> AppResult<(file_record::Model, Vec<u8>)> {
    let rec = file_record::Entity::find_by_id(id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest("文件不存在".into()))?;
    let config = file_config::Entity::find_by_id(rec.config_id as i64)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest("文件存储配置不存在".into()))?;
    let content = storage::get_content(&config.storage, &config.config, &rec.path).await?;
    Ok((rec, content))
  }

  pub async fn file_list(state: &AppState, name: Option<&str>, offset: u64, limit: u64) -> AppResult<(Vec<file_record::Model>, u64)> {
    let mut q = file_record::Entity::find();
    if let Some(n) = name.filter(|s| !s.is_empty()) {
      q = q.filter(file_record::Column::Name.contains(n));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q.order_by_desc(file_record::Column::Id).offset(Some(offset)).limit(Some(limit)).all(&state.db_admin).await.db_err()?;
    Ok((rows, total))
  }

  // 删除文件：先删存储再删记录
  pub async fn delete_file(state: &AppState, ids: Vec<i64>) -> AppResult<()> {
    let records = file_record::Entity::find().filter(file_record::Column::Id.is_in(ids.clone())).all(&state.db_admin).await.db_err()?;
    for rec in &records {
      if let Some(config) = file_config::Entity::find_by_id(rec.config_id as i64).one(&state.db_admin).await.db_err()? {
        let _ = storage::delete(&config.storage, &config.config, &rec.path).await;
      }
    }
    file_record::Entity::delete_many().filter(file_record::Column::Id.is_in(ids)).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }

  // ========== 存储配置 ==========

  pub async fn config_list(state: &AppState, name: Option<&str>, offset: u64, limit: u64) -> AppResult<(Vec<file_config::Model>, u64)> {
    let mut q = file_config::Entity::find();
    if let Some(n) = name.filter(|s| !s.is_empty()) {
      q = q.filter(file_config::Column::Name.contains(n));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let mut rows = q.order_by_asc(file_config::Column::CreateTime).offset(Some(offset)).limit(Some(limit)).all(&state.db_admin).await.db_err()?;
    // 出参打码 config 内密钥子键
    for r in &mut rows {
      r.config = mask_config(&r.config);
    }
    Ok((rows, total))
  }

  pub async fn find_config(state: &AppState, id: i64) -> AppResult<Option<file_config::Model>> {
    file_config::Entity::find_by_id(id).one(&state.db_admin).await.db_err()
  }

  pub async fn add_config(state: &AppState, name: String, storage_type: String, config: Value, master: String) -> AppResult<()> {
    let now = time_utils::now_utc();
    let model = file_config::ActiveModel {
      name: Set(name),
      storage: Set(if storage_type.is_empty() { "local".into() } else { storage_type }),
      config: Set(config),
      master: Set(if master.is_empty() { "0".into() } else { master }),
      create_time: Set(now),
      update_time: Set(now),
      create_by: Set(String::new()),
      update_by: Set(String::new()),
      remark: Set(Some(String::new())),
      ..Default::default()
    };
    file_config::Entity::insert(model).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn update_config(state: &AppState, id: i64, name: String, storage_type: String, config: Value, master: String) -> AppResult<()> {
    let exist = Self::find_config(state, id).await?.ok_or_else(|| AppError::BadRequest("存储配置不存在".into()))?;
    let merged = merge_config_secrets(config, &exist.config);
    let mut active: file_config::ActiveModel = exist.into();
    active.name = Set(name);
    active.storage = Set(storage_type);
    active.config = Set(merged);
    active.master = Set(master);
    active.update_time = Set(time_utils::now_utc());
    active.update(&state.db_admin).await.db_err()?;
    Ok(())
  }

  // 设为主配置：清掉其他主标记，仅此一个为主
  pub async fn set_master(state: &AppState, id: i64) -> AppResult<()> {
    Self::find_config(state, id).await?.ok_or_else(|| AppError::BadRequest("存储配置不存在".into()))?;
    let now = time_utils::now_utc();
    file_config::Entity::update_many()
      .col_expr(file_config::Column::Master, sea_orm::sea_query::Expr::value("0"))
      .col_expr(file_config::Column::UpdateTime, sea_orm::sea_query::Expr::value(now))
      .filter(file_config::Column::Master.eq("1"))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    file_config::Entity::update_many()
      .col_expr(file_config::Column::Master, sea_orm::sea_query::Expr::value("1"))
      .col_expr(file_config::Column::UpdateTime, sea_orm::sea_query::Expr::value(now))
      .filter(file_config::Column::Id.eq(id))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  pub async fn delete_config(state: &AppState, ids: Vec<i64>) -> AppResult<()> {
    file_config::Entity::delete_many().filter(file_config::Column::Id.is_in(ids)).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }
}

fn is_masked_or_empty_value(v: Option<&Value>) -> bool {
  match v {
    None | Some(Value::Null) => true,
    Some(Value::String(s)) => qadmin_core::crypto::is_masked_or_empty(s),
    _ => false,
  }
}

// config 内密钥子键出参打码
fn mask_config(config: &Value) -> Value {
  let Some(obj) = config.as_object() else { return config.clone() };
  let mut out = obj.clone();
  for key in ["accessKey", "secretKey", "password"] {
    if out.contains_key(key) {
      out.insert(key.to_string(), json!("******"));
    }
  }
  Value::Object(out)
}

// 更新时 config 内密钥子键若留空/打码值，保持原值不覆盖
fn merge_config_secrets(incoming: Value, existing: &Value) -> Value {
  let mut out = incoming.as_object().cloned().unwrap_or_default();
  let existing_obj = existing.as_object();
  for key in ["accessKey", "secretKey", "password"] {
    if is_masked_or_empty_value(out.get(key)) {
      if let Some(v) = existing_obj.and_then(|o| o.get(key)) {
        out.insert(key.to_string(), v.clone());
      }
    }
  }
  Value::Object(out)
}
