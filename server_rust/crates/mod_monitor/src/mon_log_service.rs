use fred::interfaces::KeysInterface;
use sea_orm::*;

use crate::entities::{monitor_logininfor, monitor_oper_log};
use qadmin_core::error::{AppResult, IntoCacheError, IntoDatabaseError};
use qadmin_core::response::PageData;
use qadmin_infra::app_state::AppState;

use crate::monitor_dto::{LoginInforListQuery, OperLogListQuery};

pub struct LogService;

impl LogService {
  // ========== 操作日志 ==========

  fn apply_oper_filters(
    mut select: Select<monitor_oper_log::Entity>,
    query: &OperLogListQuery,
  ) -> Select<monitor_oper_log::Entity> {
    if let Some(ref title) = query.title {
      select = select.filter(monitor_oper_log::Column::Title.contains(title));
    }
    if let Some(ref bt) = query.business_type {
      select = select.filter(monitor_oper_log::Column::BusinessType.eq(bt));
    }
    if let Some(ref name) = query.oper_name {
      select = select.filter(monitor_oper_log::Column::OperName.contains(name));
    }
    if let Some(status) = query.status {
      select = select.filter(monitor_oper_log::Column::Status.eq(status));
    }
    // 日期范围
    if let Some(ref params) = query.params {
      if let Some(begin) = &params.begin_time {
        if let Some(b) = qadmin_core::time_utils::biz_begin_to_utc(begin) {
          select = select.filter(monitor_oper_log::Column::OperTime.gte(b));
        }
      }
      if let Some(end) = &params.end_time {
        if let Some(e) = qadmin_core::time_utils::biz_end_exclusive_to_utc(end) {
          select = select.filter(monitor_oper_log::Column::OperTime.lt(e));
        }
      }
    }
    select
  }

  fn apply_oper_sort(
    mut select: Select<monitor_oper_log::Entity>,
    query: &OperLogListQuery,
  ) -> Select<monitor_oper_log::Entity> {
    const SORT_WHITELIST: &[&str] = &["operId", "title", "businessType", "operName", "operTime", "status"];
    if let Some(ref col) = query.pagination.order_by_column {
      if SORT_WHITELIST.contains(&col.as_str()) {
        let dir = if query.pagination.is_asc.as_deref() == Some("descending") { Order::Desc } else { Order::Asc };
        let column = match col.as_str() {
          "operId" => monitor_oper_log::Column::OperId,
          "title" => monitor_oper_log::Column::Title,
          "businessType" => monitor_oper_log::Column::BusinessType,
          "operName" => monitor_oper_log::Column::OperName,
          "operTime" => monitor_oper_log::Column::OperTime,
          "status" => monitor_oper_log::Column::Status,
          _ => monitor_oper_log::Column::OperId,
        };
        select = select.order_by(column, dir);
      }
    }
    // 次级排序
    select = select.order_by_desc(monitor_oper_log::Column::OperTime);
    select
  }

  pub async fn oper_list(
    state: &AppState,
    query: &OperLogListQuery,
  ) -> AppResult<PageData<monitor_oper_log::Model>> {
    let mut select = monitor_oper_log::Entity::find();
    select = Self::apply_oper_filters(select, query);

    let total = select.clone().count(&state.db_admin).await.db_err()?;

    select = Self::apply_oper_sort(select, query);
    let rows = select
      .offset(Some(query.pagination.offset()))
      .limit(Some(query.pagination.limit()))
      .all(&state.db_admin)
      .await
      .db_err()?;

    Ok(PageData::new(rows, total))
  }

  pub async fn oper_list_all(
    state: &AppState,
    query: &OperLogListQuery,
  ) -> AppResult<Vec<monitor_oper_log::Model>> {
    let mut select = monitor_oper_log::Entity::find();
    select = Self::apply_oper_filters(select, query);
    select = Self::apply_oper_sort(select, query);
    select.all(&state.db_admin).await.db_err()
  }

  pub async fn oper_remove(state: &AppState, oper_ids: Vec<i64>) -> AppResult<()> {
    monitor_oper_log::Entity::delete_many()
      .filter(monitor_oper_log::Column::OperId.is_in(oper_ids))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  pub async fn oper_clean(state: &AppState) -> AppResult<()> {
    monitor_oper_log::Entity::delete_many()
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  // ========== 登录日志 ==========

  fn apply_login_filters(
    mut select: Select<monitor_logininfor::Entity>,
    query: &LoginInforListQuery,
  ) -> Select<monitor_logininfor::Entity> {
    if let Some(ref name) = query.user_name {
      select = select.filter(monitor_logininfor::Column::UserName.contains(name));
    }
    if let Some(ref ip) = query.ipaddr {
      select = select.filter(monitor_logininfor::Column::Ipaddr.contains(ip));
    }
    if let Some(ref status) = query.status {
      select = select.filter(monitor_logininfor::Column::Status.eq(status));
    }
    // 日期范围
    if let Some(ref params) = query.params {
      if let Some(begin) = &params.begin_time {
        if let Some(b) = qadmin_core::time_utils::biz_begin_to_utc(begin) {
          select = select.filter(monitor_logininfor::Column::LoginTime.gte(b));
        }
      }
      if let Some(end) = &params.end_time {
        if let Some(e) = qadmin_core::time_utils::biz_end_exclusive_to_utc(end) {
          select = select.filter(monitor_logininfor::Column::LoginTime.lt(e));
        }
      }
    }
    select
  }

  fn apply_login_sort(
    mut select: Select<monitor_logininfor::Entity>,
    query: &LoginInforListQuery,
  ) -> Select<monitor_logininfor::Entity> {
    const SORT_WHITELIST: &[&str] = &["infoId", "userName", "ipaddr", "loginTime", "status", "riskScore"];
    if let Some(ref col) = query.pagination.order_by_column {
      if SORT_WHITELIST.contains(&col.as_str()) {
        let dir = if query.pagination.is_asc.as_deref() == Some("descending") { Order::Desc } else { Order::Asc };
        let column = match col.as_str() {
          "infoId" => monitor_logininfor::Column::InfoId,
          "userName" => monitor_logininfor::Column::UserName,
          "ipaddr" => monitor_logininfor::Column::Ipaddr,
          "loginTime" => monitor_logininfor::Column::LoginTime,
          "status" => monitor_logininfor::Column::Status,
          "riskScore" => monitor_logininfor::Column::RiskScore,
          _ => monitor_logininfor::Column::InfoId,
        };
        select = select.order_by(column, dir);
      }
    }
    // 次级排序
    select = select.order_by_desc(monitor_logininfor::Column::LoginTime);
    select
  }

  pub async fn login_list(
    state: &AppState,
    query: &LoginInforListQuery,
  ) -> AppResult<PageData<monitor_logininfor::Model>> {
    let mut select = monitor_logininfor::Entity::find();
    select = Self::apply_login_filters(select, query);

    let total = select.clone().count(&state.db_admin).await.db_err()?;

    select = Self::apply_login_sort(select, query);
    let rows = select
      .offset(Some(query.pagination.offset()))
      .limit(Some(query.pagination.limit()))
      .all(&state.db_admin)
      .await
      .db_err()?;

    Ok(PageData::new(rows, total))
  }

  pub async fn login_list_all(
    state: &AppState,
    query: &LoginInforListQuery,
  ) -> AppResult<Vec<monitor_logininfor::Model>> {
    let mut select = monitor_logininfor::Entity::find();
    select = Self::apply_login_filters(select, query);
    select = Self::apply_login_sort(select, query);
    select.all(&state.db_admin).await.db_err()
  }

  pub async fn login_remove(state: &AppState, info_ids: Vec<i64>) -> AppResult<()> {
    monitor_logininfor::Entity::delete_many()
      .filter(monitor_logininfor::Column::InfoId.is_in(info_ids))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  pub async fn login_clean(state: &AppState) -> AppResult<()> {
    monitor_logininfor::Entity::delete_many()
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  pub async fn login_unlock(state: &AppState, user_name: &str) -> AppResult<()> {
    if user_name.is_empty() {
      return Ok(());
    }
    let rows = monitor_logininfor::Entity::find()
      .filter(monitor_logininfor::Column::UserName.eq(user_name))
      .order_by_desc(monitor_logininfor::Column::InfoId)
      .limit(1)
      .all(&state.db_admin)
      .await
      .db_err()?;
    let Some(ipaddr) = rows
      .first()
      .and_then(|row| row.ipaddr.as_ref())
      .filter(|ip| !ip.is_empty())
    else {
      return Ok(());
    };
    let _: () = state
      .redis
      .del(qadmin_core::redis_keys::admin_login_attempts(ipaddr))
      .await
      .cache_err()?;
    Ok(())
  }
}
