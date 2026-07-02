use sea_orm::*;
use sea_orm::sea_query::Expr;

use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

use crate::entities::{parse_menu_ids, sys_tenant_package as pkg};
use crate::tenant_dto::CreatePackageBody;

pub struct PackageService;

impl PackageService {
  pub async fn find_by_id(state: &AppState, package_id: i32) -> AppResult<Option<pkg::Model>> {
    pkg::Entity::find()
      .filter(pkg::Column::PackageId.eq(package_id))
      .filter(pkg::Column::DelFlag.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()
  }

  // 校验套餐合法（存在/未停用），返回套餐
  pub async fn valid_package(state: &AppState, package_id: i32) -> AppResult<pkg::Model> {
    let p = Self::find_by_id(state, package_id)
      .await?
      .ok_or_else(|| AppError::BadRequest("租户套餐不存在".into()))?;
    if p.status == "1" {
      return Err(AppError::BadRequest(format!("套餐【{}】已被停用", p.name)));
    }
    Ok(p)
  }

  pub async fn list(
    state: &AppState,
    name: Option<&str>,
    status: Option<&str>,
    offset: u64,
    limit: u64,
  ) -> AppResult<(Vec<pkg::Model>, u64)> {
    let mut q = pkg::Entity::find().filter(pkg::Column::DelFlag.eq("0"));
    if let Some(n) = name.filter(|s| !s.is_empty()) {
      q = q.filter(pkg::Column::Name.contains(n));
    }
    if let Some(s) = status.filter(|s| !s.is_empty()) {
      q = q.filter(pkg::Column::Status.eq(s));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q
      .order_by_asc(pkg::Column::CreateTime)
      .offset(Some(offset))
      .limit(Some(limit))
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok((rows, total))
  }

  pub async fn list_enabled(state: &AppState) -> AppResult<Vec<serde_json::Value>> {
    let rows = pkg::Entity::find()
      .filter(pkg::Column::DelFlag.eq("0"))
      .filter(pkg::Column::Status.eq("0"))
      .order_by_asc(pkg::Column::CreateTime)
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok(
      rows
        .into_iter()
        .map(|p| serde_json::json!({ "packageId": p.package_id, "name": p.name }))
        .collect(),
    )
  }

  pub async fn add(state: &AppState, body: CreatePackageBody) -> AppResult<()> {
    Self::valid_name_duplicate(state, &body.name, 0).await?;
    let now = time_utils::now_utc();
    let menu_ids = serde_json::to_value(&body.menu_ids).unwrap_or(serde_json::json!([]));
    let model = pkg::ActiveModel {
      name: Set(body.name),
      status: Set(body.status.unwrap_or_else(|| "0".into())),
      menu_ids: Set(menu_ids),
      del_flag: Set("0".into()),
      create_time: Set(now),
      update_time: Set(now),
      create_by: Set(String::new()),
      update_by: Set(String::new()),
      remark: Set(Some(String::new())),
      ..Default::default()
    };
    pkg::Entity::insert(model).exec(&state.db_admin).await.db_err()?;
    Ok(())
  }

  // 编辑套餐；菜单变化返回 true（调用方据此级联更新租户角色）
  pub async fn update(
    state: &AppState,
    package_id: i32,
    name: String,
    status: Option<String>,
    menu_ids: Vec<i32>,
  ) -> AppResult<bool> {
    let old = Self::find_by_id(state, package_id)
      .await?
      .ok_or_else(|| AppError::BadRequest("套餐不存在".into()))?;
    Self::valid_name_duplicate(state, &name, package_id).await?;

    let mut old_ids = parse_menu_ids(&old.menu_ids);
    let mut new_ids = menu_ids.clone();
    old_ids.sort_unstable();
    new_ids.sort_unstable();
    let menu_changed = old_ids != new_ids;

    let now = time_utils::now_utc();
    let mut active: pkg::ActiveModel = old.into();
    active.name = Set(name);
    if let Some(s) = status {
      active.status = Set(s);
    }
    active.menu_ids = Set(serde_json::to_value(&menu_ids).unwrap_or(serde_json::json!([])));
    active.update_time = Set(now);
    active.update(&state.db_admin).await.db_err()?;
    Ok(menu_changed)
  }

  pub async fn delete(
    state: &AppState,
    package_ids: Vec<i32>,
    count_in_use: impl Fn(i32) -> std::pin::Pin<Box<dyn std::future::Future<Output = AppResult<u64>> + Send>>,
  ) -> AppResult<()> {
    for id in &package_ids {
      let used = count_in_use(*id).await?;
      if used > 0 {
        let name = Self::find_by_id(state, *id)
          .await?
          .map(|p| p.name)
          .unwrap_or_else(|| id.to_string());
        return Err(AppError::BadRequest(format!(
          "套餐【{}】仍被 {} 个租户使用，无法删除",
          name, used
        )));
      }
    }
    pkg::Entity::update_many()
      .col_expr(pkg::Column::DelFlag, Expr::value("2"))
      .col_expr(pkg::Column::UpdateTime, Expr::value(time_utils::now_utc()))
      .filter(pkg::Column::PackageId.is_in(package_ids))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  async fn valid_name_duplicate(state: &AppState, name: &str, exclude_id: i32) -> AppResult<()> {
    let exist = pkg::Entity::find()
      .filter(pkg::Column::Name.eq(name))
      .filter(pkg::Column::DelFlag.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?;
    if let Some(p) = exist
      && p.package_id != exclude_id {
        return Err(AppError::BadRequest("套餐名已存在，请更换".into()));
      }
    Ok(())
  }
}
