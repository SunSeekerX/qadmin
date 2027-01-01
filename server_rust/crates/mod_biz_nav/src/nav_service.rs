use sea_orm::*;
use serde::Serialize;

use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

use crate::entities::{biz_nav_category as category, biz_nav_website as website};
use crate::nav_dto::{CreateCategoryBody, CreateWebsiteBody, UpdateCategoryBody, UpdateWebsiteBody};

pub struct NavService;

impl NavService {
  // ========== 分类 ==========

  pub async fn get_categories(state: &AppState) -> AppResult<Vec<category::Model>> {
    category::Entity::find()
      .order_by_asc(category::Column::Sort)
      .all(&state.db_admin)
      .await
      .db_err()
  }

  pub async fn get_categories_paging(
    state: &AppState,
    name: Option<&str>,
    remark: Option<&str>,
    offset: u64,
    limit: u64,
  ) -> AppResult<(Vec<category::Model>, u64)> {
    let mut base = category::Entity::find();
    if let Some(n) = name.map(str::trim).filter(|s| !s.is_empty()) {
      base = base.filter(category::Column::Name.contains(n));
    }
    if let Some(r) = remark.map(str::trim).filter(|s| !s.is_empty()) {
      base = base.filter(category::Column::Remark.contains(r));
    }
    let total = base.clone().count(&state.db_admin).await.db_err()?;
    let rows = base
      .order_by_asc(category::Column::Sort)
      .order_by_asc(category::Column::CreateTime)
      .offset(Some(offset))
      .limit(Some(limit))
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok((rows, total))
  }

  pub async fn get_category_by_id(state: &AppState, id: i32) -> AppResult<category::Model> {
    category::Entity::find_by_id(id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound(format!("分类ID {} 不存在", id)))
  }

  pub async fn create_category(
    state: &AppState,
    body: CreateCategoryBody,
    operator: &str,
  ) -> AppResult<category::Model> {
    let now = time_utils::now_utc();
    let model = category::ActiveModel {
      name: Set(body.name),
      sort: Set(body.sort.unwrap_or(0)),
      create_by: Set(operator.to_string()),
      update_by: Set(operator.to_string()),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(body.remark.unwrap_or_default()),
      ..Default::default()
    };
    model.insert(&state.db_admin).await.db_err()
  }

  pub async fn update_category(
    state: &AppState,
    id: i32,
    body: UpdateCategoryBody,
    operator: &str,
  ) -> AppResult<category::Model> {
    let found = Self::get_category_by_id(state, id).await?;
    let mut active: category::ActiveModel = found.into();
    if let Some(name) = body.name {
      active.name = Set(name);
    }
    if let Some(sort) = body.sort {
      active.sort = Set(sort);
    }
    if let Some(remark) = body.remark {
      active.remark = Set(remark);
    }
    active.update_by = Set(operator.to_string());
    active.update_time = Set(time_utils::now_utc());
    active.update(&state.db_admin).await.db_err()
  }

  fn category_lock_query(ids: &[i32]) -> Select<category::Entity> {
    category::Entity::find()
      .select_only()
      .column(category::Column::Id)
      .filter(category::Column::Id.is_in(ids.iter().copied()))
      .order_by_asc(category::Column::Id)
      .lock_exclusive()
  }

  async fn lock_categories(txn: &DatabaseTransaction, ids: &[i32], required: bool) -> AppResult<()> {
    let locked = Self::category_lock_query(ids)
      .into_tuple::<i32>()
      .all(txn)
      .await
      .db_err()?;
    if required && locked.is_empty() {
      return Err(AppError::NotFound(format!("分类ID {} 不存在", ids[0])));
    }
    Ok(())
  }

  pub async fn delete_category(state: &AppState, id: i32) -> AppResult<()> {
    let txn = state.db_admin.begin().await.db_err()?;
    Self::lock_categories(&txn, &[id], true).await?;
    website::Entity::delete_many()
      .filter(website::Column::CategoryId.eq(id))
      .exec(&txn)
      .await
      .db_err()?;
    category::Entity::delete_by_id(id).exec(&txn).await.db_err()?;
    txn.commit().await.db_err()?;
    Ok(())
  }

  pub async fn delete_category_by_ids(state: &AppState, ids: Vec<i32>) -> AppResult<()> {
    if ids.is_empty() {
      return Ok(());
    }
    let txn = state.db_admin.begin().await.db_err()?;
    Self::lock_categories(&txn, &ids, false).await?;
    website::Entity::delete_many()
      .filter(website::Column::CategoryId.is_in(ids.clone()))
      .exec(&txn)
      .await
      .db_err()?;
    category::Entity::delete_many()
      .filter(category::Column::Id.is_in(ids))
      .exec(&txn)
      .await
      .db_err()?;
    txn.commit().await.db_err()?;
    Ok(())
  }

  // ========== 网站 ==========

  pub async fn get_websites(state: &AppState) -> AppResult<Vec<website::Model>> {
    website::Entity::find()
      .order_by_asc(website::Column::Sort)
      .all(&state.db_admin)
      .await
      .db_err()
  }

  pub async fn get_website_by_id(state: &AppState, id: i32) -> AppResult<website::Model> {
    website::Entity::find_by_id(id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound(format!("网站ID {} 不存在", id)))
  }

  pub async fn get_websites_by_category(
    state: &AppState,
    category_id: i32,
  ) -> AppResult<Vec<website::Model>> {
    website::Entity::find()
      .filter(website::Column::CategoryId.eq(category_id))
      .order_by_asc(website::Column::Sort)
      .all(&state.db_admin)
      .await
      .db_err()
  }

  pub async fn get_websites_by_category_paging(
    state: &AppState,
    category_id: i32,
    name: Option<&str>,
    url: Option<&str>,
    offset: u64,
    limit: u64,
  ) -> AppResult<(Vec<website::Model>, u64)> {
    let mut base = website::Entity::find().filter(website::Column::CategoryId.eq(category_id));
    if let Some(n) = name.map(str::trim).filter(|s| !s.is_empty()) {
      base = base.filter(website::Column::Name.contains(n));
    }
    if let Some(u) = url.map(str::trim).filter(|s| !s.is_empty()) {
      base = base.filter(website::Column::Url.contains(u));
    }
    let total = base.clone().count(&state.db_admin).await.db_err()?;
    let rows = base
      .order_by_asc(website::Column::Sort)
      .order_by_asc(website::Column::CreateTime)
      .offset(Some(offset))
      .limit(Some(limit))
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok((rows, total))
  }

  pub async fn create_website(
    state: &AppState,
    body: CreateWebsiteBody,
    operator: &str,
  ) -> AppResult<website::Model> {
    let txn = state.db_admin.begin().await.db_err()?;
    Self::lock_categories(&txn, &[body.category_id], true).await?;
    let now = time_utils::now_utc();
    let model = website::ActiveModel {
      name: Set(body.name),
      description: Set(body.description.unwrap_or_default()),
      url: Set(body.url),
      color: Set(body.color),
      sort: Set(body.sort.unwrap_or(0)),
      category_id: Set(body.category_id),
      create_by: Set(operator.to_string()),
      update_by: Set(operator.to_string()),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(body.remark.unwrap_or_default()),
      ..Default::default()
    };
    let created = model.insert(&txn).await.db_err()?;
    txn.commit().await.db_err()?;
    Ok(created)
  }

  pub async fn update_website(
    state: &AppState,
    id: i32,
    body: UpdateWebsiteBody,
    operator: &str,
  ) -> AppResult<website::Model> {
    let txn = state.db_admin.begin().await.db_err()?;
    if let Some(cid) = body.category_id {
      Self::lock_categories(&txn, &[cid], true).await?;
    }
    let found = website::Entity::find_by_id(id)
      .lock_exclusive()
      .one(&txn)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound(format!("网站ID {} 不存在", id)))?;
    let mut active: website::ActiveModel = found.into();
    if let Some(name) = body.name {
      active.name = Set(name);
    }
    if let Some(desc) = body.description {
      active.description = Set(desc);
    }
    if let Some(url) = body.url {
      active.url = Set(url);
    }
    if let Some(color) = body.color {
      active.color = Set(Some(color));
    }
    if let Some(sort) = body.sort {
      active.sort = Set(sort);
    }
    if let Some(cid) = body.category_id {
      active.category_id = Set(cid);
    }
    if let Some(remark) = body.remark {
      active.remark = Set(remark);
    }
    active.update_by = Set(operator.to_string());
    active.update_time = Set(time_utils::now_utc());
    let updated = active.update(&txn).await.db_err()?;
    txn.commit().await.db_err()?;
    Ok(updated)
  }

  pub async fn delete_website_by_id(state: &AppState, id: i32) -> AppResult<()> {
    Self::get_website_by_id(state, id).await?;
    website::Entity::delete_by_id(id).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn delete_website_by_ids(state: &AppState, ids: Vec<i32>) -> AppResult<()> {
    if ids.is_empty() {
      return Ok(());
    }
    website::Entity::delete_many()
      .filter(website::Column::Id.is_in(ids))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  // 更新排序（kind: "category" | "website"）
  pub async fn update_sort(state: &AppState, kind: &str, id: i32, sort: i32) -> AppResult<()> {
    // UPDATE 必设 updateTime（对齐 NestJS updateSort）
    let now = time_utils::now_utc();
    if kind == "category" {
      let active = category::ActiveModel {
        id: Set(id),
        sort: Set(sort),
        update_time: Set(now),
        ..Default::default()
      };
      category::Entity::update(active)
        .exec(&state.db_admin)
        .await
        .db_err()?;
    } else {
      let active = website::ActiveModel {
        id: Set(id),
        sort: Set(sort),
        update_time: Set(now),
        ..Default::default()
      };
      website::Entity::update(active)
        .exec(&state.db_admin)
        .await
        .db_err()?;
    }
    Ok(())
  }

  // 组装完整导航树（对齐 NestJS getFullNavData，分类与网站均按 sort 升序）
  pub async fn get_full_nav_data(state: &AppState) -> AppResult<Vec<NavDataItem>> {
    let categories = Self::get_categories(state).await?;
    let websites = Self::get_websites(state).await?;
    let mut result: Vec<NavDataItem> = categories
      .into_iter()
      .map(|cat| {
        let mut items: Vec<NavDataWebsite> = websites
          .iter()
          .filter(|w| w.category_id == cat.id)
          .map(|w| NavDataWebsite {
            id: w.id,
            name: w.name.clone(),
            description: w.description.clone(),
            url: w.url.clone(),
            color: w.color.clone(),
            sort: w.sort,
          })
          .collect();
        items.sort_by_key(|i| i.sort);
        NavDataItem {
          id: cat.id,
          name: cat.name,
          sort: cat.sort,
          items,
        }
      })
      .collect();
    result.sort_by_key(|i| i.sort);
    Ok(result)
  }
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct NavDataWebsite {
  pub id: i32,
  pub name: String,
  pub description: String,
  pub url: String,
  pub color: Option<String>,
  pub sort: i32,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct NavDataItem {
  pub id: i32,
  pub name: String,
  pub sort: i32,
  pub items: Vec<NavDataWebsite>,
}

#[cfg(test)]
mod tests {
  use sea_orm::{DbBackend, QueryTrait};

  use super::NavService;

  #[test]
  fn category_lock_for_single_and_batch_targets() {
    for ids in [vec![1], vec![3, 1]] {
      let sql = NavService::category_lock_query(&ids).build(DbBackend::MySql).to_string();
      assert!(sql.contains("WHERE `biz_nav_category`.`id` IN"), "{sql}");
      assert!(sql.ends_with("ORDER BY `biz_nav_category`.`id` ASC FOR UPDATE"), "{sql}");
    }
  }
}
