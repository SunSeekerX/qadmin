// 代理分组 CRUD 与代理-分组多对多绑定管理
use std::collections::HashMap;

use sea_orm::*;

use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;
use qadmin_mod_base_tenant::tenant_context;

use crate::entities::{biz_proxy, biz_proxy_group, biz_proxy_group_rel};
use crate::proxy_dto::*;
use crate::proxy_service::{ProxyService, sanitize_transport_config, tenant_filter, validate_transport_profile};

impl ProxyService {
  // ========== 分组管理 ==========

  pub async fn find_all_groups(state: &AppState) -> AppResult<Vec<biz_proxy_group::Model>> {
    biz_proxy_group::Entity::find()
      .filter(tenant_filter(biz_proxy_group::Column::TenantId))
      .order_by_asc(biz_proxy_group::Column::Sort)
      .order_by_asc(biz_proxy_group::Column::Id)
      .all(&state.db_admin)
      .await
      .db_err()
  }

  pub async fn find_group_by_id(state: &AppState, id: i32) -> AppResult<biz_proxy_group::Model> {
    biz_proxy_group::Entity::find_by_id(id)
      .filter(tenant_filter(biz_proxy_group::Column::TenantId))
      .one(&state.db_admin).await.db_err()?
      .ok_or_else(|| qadmin_core::i18n::biz("NOT_FOUND", None))
  }

  pub async fn create_group(
    state: &AppState,
    body: CreateProxyGroupBody,
    create_by: &str,
  ) -> AppResult<biz_proxy_group::Model> {
    validate_transport_profile(state, body.transport_config.as_ref().and_then(Option::as_ref)).await?;
    let now = time_utils::now_utc();
    let model = biz_proxy_group::ActiveModel {
      tenant_id: Set(tenant_context::tenant_for_insert()),
      name: Set(body.name),
      description: Set(body.description),
      status: Set(body.status.unwrap_or(1)),
      sort: Set(body.sort.unwrap_or(0)),
      transport_config: Set(sanitize_transport_config(body.transport_config.flatten())),
      create_by: Set(Some(create_by.to_string())),
      update_by: Set(Some(create_by.to_string())),
      create_time: Set(now),
      update_time: Set(now),
      ..Default::default()
    };
    let result = biz_proxy_group::Entity::insert(model)
      .exec(&state.db_admin)
      .await
      .db_err()?;

    Self::find_group_by_id(state, result.last_insert_id).await
  }

  pub async fn update_group(
    state: &AppState,
    id: i32,
    body: UpdateProxyGroupBody,
    update_by: &str,
  ) -> AppResult<()> {
    let group = Self::find_group_by_id(state, id).await?;
    validate_transport_profile(state, body.transport_config.as_ref().and_then(Option::as_ref)).await?;

    let now = time_utils::now_utc();
    let mut active: biz_proxy_group::ActiveModel = group.into();
    if let Some(name) = body.name {
      active.name = Set(name);
    }
    if let Some(desc) = body.description {
      active.description = Set(Some(desc));
    }
    if let Some(status) = body.status {
      active.status = Set(status);
    }
    if let Some(sort) = body.sort {
      active.sort = Set(sort);
    }
    if let Some(transport_config) = body.transport_config {
      active.transport_config = Set(sanitize_transport_config(transport_config));
    }
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);

    active.update(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn delete_group(state: &AppState, id: i32) -> AppResult<()> {
    Self::find_group_by_id(state, id).await?;
    // 级联删除关联关系
    biz_proxy_group_rel::Entity::delete_many()
      .filter(tenant_filter(biz_proxy_group_rel::Column::TenantId))
      .filter(biz_proxy_group_rel::Column::GroupId.eq(id))
      .exec(&state.db_admin)
      .await
      .db_err()?;

    biz_proxy_group::Entity::delete_many()
      .filter(biz_proxy_group::Column::Id.eq(id))
      .filter(tenant_filter(biz_proxy_group::Column::TenantId))
      .exec(&state.db_admin)
      .await
      .db_err()?;

    Ok(())
  }

  pub async fn get_proxy_group_ids(state: &AppState, proxy_id: i32) -> AppResult<Vec<i32>> {
    Self::find_by_id(state, proxy_id).await?;
    let rels = biz_proxy_group_rel::Entity::find()
      .filter(tenant_filter(biz_proxy_group_rel::Column::TenantId))
      .filter(biz_proxy_group_rel::Column::ProxyId.eq(proxy_id))
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok(rels.into_iter().map(|r| r.group_id).collect())
  }

  pub async fn get_proxies_group_ids(
    state: &AppState,
    proxy_ids: Vec<i32>,
  ) -> AppResult<HashMap<i32, Vec<i32>>> {
    if proxy_ids.is_empty() {
      return Ok(HashMap::new());
    }

    let rels = biz_proxy_group_rel::Entity::find()
      .filter(tenant_filter(biz_proxy_group_rel::Column::TenantId))
      .filter(biz_proxy_group_rel::Column::ProxyId.is_in(proxy_ids))
      .all(&state.db_admin)
      .await
      .db_err()?;

    let mut map: HashMap<i32, Vec<i32>> = HashMap::new();
    for rel in rels {
      map.entry(rel.proxy_id).or_default().push(rel.group_id);
    }
    Ok(map)
  }

  pub async fn set_proxy_groups(
    state: &AppState,
    proxy_id: i32,
    group_ids: Vec<i32>,
  ) -> AppResult<()> {
    Self::find_by_id(state, proxy_id).await?;
    let unique_ids: Vec<i32> = {
      let mut seen = std::collections::HashSet::new();
      group_ids
        .into_iter()
        .filter(|id| seen.insert(*id))
        .collect()
    };
    if !unique_ids.is_empty() {
      let owned = biz_proxy_group::Entity::find()
        .filter(biz_proxy_group::Column::Id.is_in(unique_ids.clone()))
        .filter(tenant_filter(biz_proxy_group::Column::TenantId))
        .count(&state.db_admin).await.db_err()?;
      if owned != unique_ids.len() as u64 { return Err(qadmin_core::i18n::biz("NOT_FOUND", None)); }
    }
    biz_proxy_group_rel::Entity::delete_many()
      .filter(tenant_filter(biz_proxy_group_rel::Column::TenantId))
      .filter(biz_proxy_group_rel::Column::ProxyId.eq(proxy_id))
      .exec(&state.db_admin).await.db_err()?;

    let now = time_utils::now_utc();
    for group_id in unique_ids {
      let rel = biz_proxy_group_rel::ActiveModel {
        tenant_id: Set(tenant_context::tenant_for_insert()),
        proxy_id: Set(proxy_id),
        group_id: Set(group_id),
        create_time: Set(now),
        update_time: Set(now),
          ..Default::default()
      };
      biz_proxy_group_rel::Entity::insert(rel)
        .exec(&state.db_admin)
        .await
        .db_err()?;
    }

    Ok(())
  }
}
