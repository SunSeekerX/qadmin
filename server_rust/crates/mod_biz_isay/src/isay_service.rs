use sea_orm::*;
use serde::Serialize;

use qadmin_core::error::{AppResult, IntoDatabaseError};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

use crate::entities::biz_isay as isay;
use crate::isay_dto::{CreateIsayBody, UpdateIsayBody};

pub struct IsayService;

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
pub struct PublicItem {
  pub id: i32,
  pub content: String,
  pub create_time: chrono::NaiveDateTime,
}

impl From<isay::Model> for PublicItem {
  fn from(m: isay::Model) -> Self {
    Self { id: m.id, content: m.content, create_time: m.create_time }
  }
}

impl IsayService {
  pub async fn add(state: &AppState, body: CreateIsayBody, operator: &str) -> AppResult<isay::Model> {
    let now = time_utils::now_utc();
    let model = isay::ActiveModel {
      content: Set(body.content),
      status: Set(body.status.unwrap_or_else(|| "0".to_string())),
      create_by: Set(operator.to_string()),
      update_by: Set(operator.to_string()),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(String::new()),
      ..Default::default()
    };
    model.insert(&state.db_admin).await.db_err()
  }

  pub async fn update(state: &AppState, body: UpdateIsayBody, operator: &str) -> AppResult<isay::Model> {
    let now = time_utils::now_utc();
    let mut model = isay::ActiveModel {
      id: Set(body.id),
      content: Set(body.content),
      update_by: Set(operator.to_string()),
      update_time: Set(now),
      ..Default::default()
    };
    if let Some(status) = body.status {
      model.status = Set(status);
    }
    model.update(&state.db_admin).await.db_err()
  }

  pub async fn list(state: &AppState, offset: u64, limit: u64, status: Option<&str>, keyword: Option<&str>) -> AppResult<(Vec<isay::Model>, u64)> {
    let mut q = isay::Entity::find();
    if let Some(s) = status {
      q = q.filter(isay::Column::Status.eq(s));
    }
    if let Some(kw) = keyword {
      q = q.filter(isay::Column::Content.contains(kw));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q.order_by_desc(isay::Column::CreateTime)
      .offset(Some(offset))
      .limit(Some(limit))
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok((rows, total))
  }

  pub async fn public_list(state: &AppState, offset: u64, limit: u64, keyword: Option<&str>) -> AppResult<(Vec<PublicItem>, u64)> {
    let mut q = isay::Entity::find().filter(isay::Column::Status.eq("0"));
    if let Some(kw) = keyword {
      q = q.filter(isay::Column::Content.contains(kw));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q.order_by_desc(isay::Column::CreateTime)
      .offset(Some(offset))
      .limit(Some(limit))
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok((rows.into_iter().map(PublicItem::from).collect(), total))
  }

  pub async fn find_by_id(state: &AppState, id: i32) -> AppResult<Option<isay::Model>> {
    isay::Entity::find_by_id(id).one(&state.db_admin).await.db_err()
  }

  pub async fn delete(state: &AppState, id: i32) -> AppResult<()> {
    isay::Entity::delete_by_id(id).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn delete_batch(state: &AppState, ids: Vec<i32>) -> AppResult<()> {
    isay::Entity::delete_many()
      .filter(isay::Column::Id.is_in(ids))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }
}
