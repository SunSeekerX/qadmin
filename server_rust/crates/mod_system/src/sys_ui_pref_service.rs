use sea_orm::*;

use crate::entities::{sys_config, sys_ui_pref, sys_user};
use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::pagination::{DEFAULT_PAGE_SIZES, MAX_PAGE_SIZE, MIN_PAGE_SIZE};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

pub struct UiPrefService;

impl UiPrefService {
  // 读取用户分页偏好映射 {位置key: pageSize}，对齐 NestJS getPagination
  pub async fn get_pagination(state: &AppState, user_id: i32) -> AppResult<(serde_json::Value, Option<Vec<i32>>)> {
    let txn = state.db_admin.begin().await.db_err()?;
    let row = sys_ui_pref::Entity::find()
      .filter(sys_ui_pref::Column::UserId.eq(user_id))
      .lock_exclusive()
      .one(&txn)
      .await
      .db_err()?;
    let map = row
      .as_ref()
      .and_then(|r| r.pagination.as_deref())
      .and_then(|s| serde_json::from_str::<serde_json::Value>(s).ok())
      .filter(|v| v.is_object())
      .unwrap_or_else(|| serde_json::json!({}));
    // 纠正结果将持久化，等到偏好锁后再从同一事务读取权威档位。
    let tiers = sys_config::Entity::find()
      .filter(sys_config::Column::ConfigKey.eq("pagination_page_sizes_admin"))
      .one(&txn)
      .await
      .db_err()?
      .and_then(|cfg| parse_page_sizes(&cfg.config_value));
    let normalized = normalize_pagination_map(map.clone(), tiers.as_deref());
    if let Some(row) = row && normalized != map {
      let mut active: sys_ui_pref::ActiveModel = row.into();
      active.pagination = Set(Some(normalized.to_string()));
      active.update_time = Set(time_utils::now_utc());
      active.update(&txn).await.db_err()?;
    }
    txn.commit().await.db_err()?;
    Ok((normalized, tiers))
  }

  fn owner_lock(user_id: i32) -> Select<sys_user::Entity> {
    sys_user::Entity::find_by_id(i64::from(user_id))
      .select_only()
      .column(sys_user::Column::UserId)
      .lock_exclusive()
  }

  // 保存某位置选择的 pageSize（读-改-写整张 JSON 映射），对齐 NestJS setPagination
  pub async fn set_pagination(
    state: &AppState,
    user_id: i32,
    key: &str,
    size: i32,
  ) -> AppResult<()> {
    let now = time_utils::now_utc();
    let txn = state.db_admin.begin().await.db_err()?;
    // 首次保存没有偏好行，先锁用户，和 Go/Nest 保持相同顺序。
    Self::owner_lock(user_id)
      .into_tuple::<i64>()
      .one(&txn)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("用户不存在".into()))?;
    let row = sys_ui_pref::Entity::find()
      .filter(sys_ui_pref::Column::UserId.eq(user_id))
      .lock_exclusive()
      .one(&txn)
      .await
      .db_err()?;
    match row {
      None => {
        let mut map = serde_json::Map::new();
        map.insert(key.to_string(), serde_json::json!(size));
        let model = sys_ui_pref::ActiveModel {
          user_id: Set(user_id),
          pagination: Set(Some(serde_json::Value::Object(map).to_string())),
          create_time: Set(now),
          update_time: Set(now),
          ..Default::default()
        };
        sys_ui_pref::Entity::insert(model)
          .exec(&txn)
          .await
          .db_err()?;
      }
      Some(r) => {
        let mut map = r
          .pagination
          .as_deref()
          .and_then(|s| serde_json::from_str::<serde_json::Map<String, serde_json::Value>>(s).ok())
          .unwrap_or_default();
        map.insert(key.to_string(), serde_json::json!(size));
        let mut active: sys_ui_pref::ActiveModel = r.into();
        active.pagination = Set(Some(serde_json::Value::Object(map).to_string()));
        active.update_time = Set(now);
        active.update(&txn).await.db_err()?;
      }
    }
    txn.commit().await.db_err()?;
    Ok(())
  }
}

// 解析 config 表的分页挡位 JSON 数组（pagination_page_sizes_admin）
// DB 配置是系统边界：解析失败/格式非法/超出约定上限返回 None，由前端用默认挡位兜底
pub fn parse_page_sizes(config_value: &str) -> Option<Vec<i32>> {
  let min_size = MIN_PAGE_SIZE as i32;
  let max_size = MAX_PAGE_SIZE as i32;
  let parsed = serde_json::from_str::<Vec<i32>>(config_value).ok()?;
  if !parsed.is_empty() && parsed.iter().all(|n| *n >= min_size && *n <= max_size) {
    Some(parsed)
  } else {
    None
  }
}

// 按支持挡位归一化单个分页偏好值：非法值返回 None，超出支持范围的值显式纠正为不超过原值的最大支持挡位（或最小挡位）
pub fn normalize_pagination_size(size: i32, allowed_sizes: Option<&[i32]>) -> Option<i32> {
  let min_size = MIN_PAGE_SIZE as i32;
  let max_size = MAX_PAGE_SIZE as i32;
  if size < min_size {
    return None;
  }
  let mut tiers: Vec<i32> = allowed_sizes
    .unwrap_or(DEFAULT_PAGE_SIZES)
    .iter()
    .copied()
    .filter(|n| *n >= min_size && *n <= max_size)
    .collect();
  if tiers.is_empty() {
    tiers.extend_from_slice(DEFAULT_PAGE_SIZES);
  }
  tiers.sort_unstable();
  tiers.dedup();
  if tiers.binary_search(&size).is_ok() {
    return Some(size);
  }
  let upper = *tiers.last().unwrap_or(&max_size);
  if size > upper {
    return Some(upper);
  }
  tiers
    .iter()
    .rev()
    .find(|&&tier| tier <= size)
    .copied()
    .or_else(|| tiers.first().copied())
}

// 归一化用户分页偏好映射，确保返回给前端的记忆值均在约定挡位范围内
pub fn normalize_pagination_map(
  raw: serde_json::Value,
  allowed_sizes: Option<&[i32]>,
) -> serde_json::Value {
  let Some(obj) = raw.as_object() else {
    return serde_json::json!({});
  };
  let mut normalized = serde_json::Map::with_capacity(obj.len());
  for (key, value) in obj {
    if let Some(size) = value.as_i64().and_then(|n| i32::try_from(n).ok())
      && let Some(valid) = normalize_pagination_size(size, allowed_sizes)
    {
      normalized.insert(key.clone(), serde_json::json!(valid));
    }
  }
  serde_json::Value::Object(normalized)
}

#[cfg(test)]
mod tests {
  use validator::Validate;

  use super::*;
  use crate::system_dto::UpdatePaginationPrefBody;

  #[test]
  fn first_save_locks_existing_user_by_id() {
    let sql = UiPrefService::owner_lock(42).build(DbBackend::MySql).to_string();
    assert!(sql.contains("FROM `sys_user` WHERE `sys_user`.`user_id` = 42"), "{sql}");
    assert!(sql.ends_with("FOR UPDATE"), "{sql}");
  }

  #[test]
  fn parse_page_sizes_enforces_1_to_1000_contract() {
    assert_eq!(
      parse_page_sizes("[10,20,30,50,100,200,300,500,1000]"),
      Some(vec![10, 20, 30, 50, 100, 200, 300, 500, 1000])
    );
    assert_eq!(parse_page_sizes("[10,20,2000]"), None);
    assert_eq!(parse_page_sizes("[0,10,20]"), None);
    assert_eq!(parse_page_sizes("[]"), None);
  }

  #[test]
  fn normalize_pagination_map_corrects_out_of_range_preferences() {
    let raw = serde_json::json!({
      "system:user": 1000,
      "over:limit": 2000,
      "between:tiers": 750,
      "invalid:zero": 0,
      "invalid:neg": -10,
    });
    assert_eq!(
      normalize_pagination_map(raw.clone(), None),
      serde_json::json!({
        "system:user": 1000,
        "over:limit": 1000,
        "between:tiers": 500,
      })
    );

    // 系统配置仅开放至 500 档时，显式纠正旧 1000 偏好到 500
    assert_eq!(
      normalize_pagination_map(raw, Some(&[10, 20, 50, 500])),
      serde_json::json!({
        "system:user": 500,
        "over:limit": 500,
        "between:tiers": 500,
      })
    );
  }

  #[test]
  fn pref_dto_accepts_1000_and_rejects_out_of_range() {
    let ok = UpdatePaginationPrefBody {
      key: "system:user".to_string(),
      size: 1000,
    };
    assert!(ok.validate().is_ok());

    let too_big = UpdatePaginationPrefBody {
      key: "system:user".to_string(),
      size: 1001,
    };
    assert!(too_big.validate().is_err());

    let zero = UpdatePaginationPrefBody {
      key: "system:user".to_string(),
      size: 0,
    };
    assert!(zero.validate().is_err());
  }
}
