use sea_orm::*;

use crate::entities::sys_ui_pref;
use qadmin_core::error::{AppResult, IntoDatabaseError};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

pub struct UiPrefService;

impl UiPrefService {
  // 读取用户分页偏好映射 {位置key: pageSize}，对齐 NestJS getPagination
  pub async fn get_pagination(state: &AppState, user_id: i32) -> AppResult<serde_json::Value> {
    let row = sys_ui_pref::Entity::find()
      .filter(sys_ui_pref::Column::UserId.eq(user_id))
      .one(&state.db_admin)
      .await
      .db_err()?;
    let map = row
      .and_then(|r| r.pagination)
      .and_then(|s| serde_json::from_str::<serde_json::Value>(&s).ok())
      .filter(|v| v.is_object())
      .unwrap_or_else(|| serde_json::json!({}));
    Ok(map)
  }

  // 保存某位置选择的 pageSize（读-改-写整张 JSON 映射），对齐 NestJS setPagination
  pub async fn set_pagination(
    state: &AppState,
    user_id: i32,
    key: &str,
    size: i32,
  ) -> AppResult<()> {
    let now = time_utils::now_utc();
    let row = sys_ui_pref::Entity::find()
      .filter(sys_ui_pref::Column::UserId.eq(user_id))
      .one(&state.db_admin)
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
          .exec(&state.db_admin)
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
        active.update(&state.db_admin).await.db_err()?;
      }
    }
    Ok(())
  }
}

// 解析 config 表的分页挡位 JSON 数组（pagination_page_sizes_admin）
// DB 配置是系统边界：解析失败/格式非法返回 None，由前端用默认挡位兜底
pub fn parse_page_sizes(config_value: &str) -> Option<Vec<i32>> {
  let parsed = serde_json::from_str::<Vec<i32>>(config_value).ok()?;
  if !parsed.is_empty() && parsed.iter().all(|n| *n > 0) {
    Some(parsed)
  } else {
    None
  }
}
