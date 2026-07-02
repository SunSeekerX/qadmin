use fred::prelude::*;
use sea_orm::*;

use crate::entities::{sys_dict_data, sys_dict_type};
use qadmin_core::error::{AppError, AppResult, IntoCacheError, IntoDatabaseError};
use qadmin_core::redis_keys;
use qadmin_core::response::PageData;
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

use crate::system_dto::*;

pub struct DictService;

// ========== dict_type ==========

impl DictService {
  fn apply_type_filters(
    mut select: Select<sys_dict_type::Entity>,
    query: &DictTypeListQuery,
  ) -> Select<sys_dict_type::Entity> {
    if let Some(ref name) = query.dict_name {
      select = select.filter(sys_dict_type::Column::DictName.contains(name));
    }
    if let Some(ref dt) = query.dict_type {
      select = select.filter(sys_dict_type::Column::DictType.contains(dt));
    }
    if let Some(ref status) = query.status {
      select = select.filter(sys_dict_type::Column::Status.eq(status));
    }
    if let Some(ref params) = query.params {
      if let Some(begin) = &params.begin_time {
        if let Some(b) = qadmin_core::time_utils::biz_begin_to_utc(begin) {
          select = select.filter(sys_dict_type::Column::CreateTime.gte(b));
        }
      }
      if let Some(end) = &params.end_time {
        if let Some(e) = qadmin_core::time_utils::biz_end_exclusive_to_utc(end) {
          select = select.filter(sys_dict_type::Column::CreateTime.lt(e));
        }
      }
    }
    select
  }

  pub async fn type_list(
    state: &AppState,
    query: &DictTypeListQuery,
  ) -> AppResult<PageData<sys_dict_type::Model>> {
    let select = Self::apply_type_filters(sys_dict_type::Entity::find(), query);

    let total = select.clone().count(&state.db_admin).await.db_err()?;
    let rows = select
      .order_by_desc(sys_dict_type::Column::DictId)
      .offset(Some(query.pagination.offset()))
      .limit(Some(query.pagination.limit()))
      .all(&state.db_admin)
      .await
      .db_err()?;

    Ok(PageData::new(rows, total))
  }

  pub async fn type_list_all(
    state: &AppState,
    query: &DictTypeListQuery,
  ) -> AppResult<Vec<sys_dict_type::Model>> {
    let select = Self::apply_type_filters(sys_dict_type::Entity::find(), query);
    select
      .order_by_desc(sys_dict_type::Column::DictId)
      .all(&state.db_admin)
      .await
      .db_err()
  }

  pub async fn type_detail(state: &AppState, dict_id: i64) -> AppResult<sys_dict_type::Model> {
    sys_dict_type::Entity::find_by_id(dict_id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("字典类型不存在".into()))
  }

  pub async fn type_add(
    state: &AppState,
    body: CreateDictTypeBody,
    create_by: &str,
  ) -> AppResult<()> {
    let exists = sys_dict_type::Entity::find()
      .filter(sys_dict_type::Column::DictType.eq(&body.dict_type))
      .one(&state.db_admin)
      .await
      .db_err()?;
    if exists.is_some() {
      return Err(AppError::BadRequest(format!(
        "字典类型 {} 已存在",
        body.dict_type
      )));
    }

    let now = time_utils::now_utc();
    let model = sys_dict_type::ActiveModel {
      dict_name: Set(body.dict_name),
      dict_type: Set(body.dict_type),
      status: Set(body.status.unwrap_or_else(|| "0".to_string())),
      create_by: Set(Some(create_by.to_string())),
      update_by: Set(Some(create_by.to_string())),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(body.remark.or(Some(String::new()))),
      ..Default::default()
    };

    sys_dict_type::Entity::insert(model)
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  pub async fn type_update(
    state: &AppState,
    body: UpdateDictTypeBody,
    update_by: &str,
  ) -> AppResult<()> {
    let item = sys_dict_type::Entity::find_by_id(body.dict_id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("字典类型不存在".into()))?;

    // dictType 唯一性校验（排除自身），对齐 NestJS findByDictType(type, Not(dictId))
    if let Some(ref dt) = body.dict_type {
      let dup = sys_dict_type::Entity::find()
        .filter(sys_dict_type::Column::DictType.eq(dt))
        .filter(sys_dict_type::Column::DictId.ne(body.dict_id))
        .count(&state.db_admin)
        .await
        .db_err()?;
      if dup > 0 {
        return Err(AppError::BadRequest(format!("字典类型 {dt} 已存在")));
      }
    }

    let now = time_utils::now_utc();
    let mut active: sys_dict_type::ActiveModel = item.into();
    if let Some(name) = body.dict_name {
      active.dict_name = Set(name);
    }
    if let Some(dt) = body.dict_type {
      active.dict_type = Set(dt);
    }
    if let Some(status) = body.status {
      active.status = Set(status);
    }
    if body.remark.is_some() {
      active.remark = Set(body.remark);
    }
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);

    active.update(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn type_remove(state: &AppState, dict_ids: Vec<i64>) -> AppResult<()> {
    // 删除前校验是否被字典数据引用（对齐 NestJS：非空则报错）
    if !dict_ids.is_empty() {
      let used = sys_dict_data::Entity::find()
        .filter(sys_dict_data::Column::DictTypeId.is_in(dict_ids.iter().map(|id| *id as i32).collect::<Vec<_>>()))
        .count(&state.db_admin)
        .await
        .db_err()?;
      if used > 0 {
        return Err(AppError::BadRequest("字典类型已分配字典数据，不能删除".into()));
      }
    }

    sys_dict_type::Entity::delete_many()
      .filter(sys_dict_type::Column::DictId.is_in(dict_ids))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  // ========== dict_data ==========

  // 根据 dict_type 字符串解析为 dict_id FK（对齐 Go resolveDictTypeFK）
  async fn resolve_dict_type_fk(state: &AppState, dict_type: &str) -> AppResult<i32> {
    let row = sys_dict_type::Entity::find()
      .filter(sys_dict_type::Column::DictType.eq(dict_type))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest(format!("字典类型不存在: {dict_type}")))?;
    Ok(row.dict_id as i32)
  }

  // 根据 dict_type_id 解析为 dict_type 字符串
  async fn resolve_dict_type_name(state: &AppState, dict_type_id: i32) -> AppResult<String> {
    let row = sys_dict_type::Entity::find()
      .filter(sys_dict_type::Column::DictId.eq(dict_type_id as i64))
      .one(&state.db_admin)
      .await
      .db_err()?;
    Ok(row.map(|r| r.dict_type).unwrap_or_default())
  }

  // 批量填充 dict_type 字符串（对齐 Go ListData 中 for range 填充 DictType）
  async fn fill_dict_type(state: &AppState, rows: &mut [sys_dict_data::Model]) -> AppResult<()> {
    // 收集所有非空 dict_type_id
    let ids: Vec<i32> = rows.iter().filter_map(|r| r.dict_type_id).collect();
    if ids.is_empty() {
      return Ok(());
    }
    let types = sys_dict_type::Entity::find()
      .filter(sys_dict_type::Column::DictId.is_in(ids.iter().map(|id| *id as i64).collect::<Vec<_>>()))
      .all(&state.db_admin)
      .await
      .db_err()?;
    let map: std::collections::HashMap<i32, String> = types
      .into_iter()
      .map(|t| (t.dict_id as i32, t.dict_type))
      .collect();
    for row in rows.iter_mut() {
      if let Some(id) = row.dict_type_id {
        row.dict_type = map.get(&id).cloned().unwrap_or_default();
      }
    }
    Ok(())
  }

  pub async fn data_list(
    state: &AppState,
    query: &DictDataListQuery,
  ) -> AppResult<PageData<sys_dict_data::Model>> {
    // 如果按 dict_type 字符串筛选，先解析为 FK ID
    let dict_type_id = if let Some(ref dt) = query.dict_type {
      Some(Self::resolve_dict_type_fk(state, dt).await?)
    } else {
      None
    };

    let mut select = sys_dict_data::Entity::find();
    if let Some(id) = dict_type_id {
      select = select.filter(sys_dict_data::Column::DictTypeId.eq(id));
    }
    if let Some(ref label) = query.dict_label {
      select = select.filter(sys_dict_data::Column::DictLabel.contains(label));
    }
    if let Some(ref status) = query.status {
      select = select.filter(sys_dict_data::Column::Status.eq(status));
    }

    let total = select.clone().count(&state.db_admin).await.db_err()?;
    let mut rows = select
      .order_by_asc(sys_dict_data::Column::DictSort)
      .offset(Some(query.pagination.offset()))
      .limit(Some(query.pagination.limit()))
      .all(&state.db_admin)
      .await
      .db_err()?;

    // 填充 dict_type 字符串（已知筛选类型时直接赋值，否则批量查询）
    if let Some(ref dt) = query.dict_type {
      for row in rows.iter_mut() {
        row.dict_type = dt.clone();
      }
    } else {
      Self::fill_dict_type(state, &mut rows).await?;
    }

    Ok(PageData::new(rows, total))
  }

  pub async fn data_list_all(
    state: &AppState,
    query: &DictDataListQuery,
  ) -> AppResult<Vec<sys_dict_data::Model>> {
    // 如果按 dict_type 字符串筛选，先解析为 FK ID
    let dict_type_id = if let Some(ref dt) = query.dict_type {
      Some(Self::resolve_dict_type_fk(state, dt).await?)
    } else {
      None
    };

    let mut select = sys_dict_data::Entity::find();
    if let Some(id) = dict_type_id {
      select = select.filter(sys_dict_data::Column::DictTypeId.eq(id));
    }
    if let Some(ref label) = query.dict_label {
      select = select.filter(sys_dict_data::Column::DictLabel.contains(label));
    }
    if let Some(ref status) = query.status {
      select = select.filter(sys_dict_data::Column::Status.eq(status));
    }

    let mut rows = select
      .order_by_asc(sys_dict_data::Column::DictSort)
      .all(&state.db_admin)
      .await
      .db_err()?;

    if let Some(ref dt) = query.dict_type {
      for row in rows.iter_mut() {
        row.dict_type = dt.clone();
      }
    } else {
      Self::fill_dict_type(state, &mut rows).await?;
    }
    Ok(rows)
  }

  // 按类型取字典数据：先读 L2 缓存(qadmin:sys:dict:{type})，未命中查 DB 回填，对齐 NestJS getDictDataByDictType
  pub async fn data_by_type(
    state: &AppState,
    dict_type: &str,
  ) -> AppResult<Vec<sys_dict_data::Model>> {
    let cache_key = redis_keys::sys_dict(dict_type);
    // L2 缓存命中（反序列化失败则按未命中处理，回查 DB 自愈）
    let cached: Option<String> = state.redis.get(&cache_key).await.cache_err()?;
    if let Some(s) = cached
      && let Ok(rows) = serde_json::from_str::<Vec<sys_dict_data::Model>>(&s)
    {
      return Ok(rows);
    }
    // 校验字典类型存在且启用，同时取到 dict_id（对齐 NestJS innerJoin dictType.status=0）
    let type_row = sys_dict_type::Entity::find()
      .filter(sys_dict_type::Column::DictType.eq(dict_type))
      .filter(sys_dict_type::Column::Status.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?;
    let mut rows = if let Some(ref tr) = type_row {
      sys_dict_data::Entity::find()
        .filter(sys_dict_data::Column::DictTypeId.eq(tr.dict_id as i32))
        .filter(sys_dict_data::Column::Status.eq("0"))
        .order_by_asc(sys_dict_data::Column::DictSort)
        .all(&state.db_admin)
        .await
        .db_err()?
    } else {
      Vec::new()
    };
    // 填充 dict_type 字符串
    for row in rows.iter_mut() {
      row.dict_type = dict_type.to_string();
    }
    // 回填缓存
    if let Ok(json) = serde_json::to_string(&rows) {
      let _: Result<(), _> = state
        .redis
        .set(&cache_key, json, None::<Expiration>, None::<SetOptions>, false)
        .await;
    }
    Ok(rows)
  }

  pub async fn data_detail(state: &AppState, dict_code: i64) -> AppResult<sys_dict_data::Model> {
    let mut item = sys_dict_data::Entity::find_by_id(dict_code)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("字典数据不存在".into()))?;
    // 填充 dict_type 字符串
    if let Some(id) = item.dict_type_id {
      item.dict_type = Self::resolve_dict_type_name(state, id).await?;
    }
    Ok(item)
  }

  pub async fn data_add(
    state: &AppState,
    body: CreateDictDataBody,
    create_by: &str,
  ) -> AppResult<()> {
    // 解析 dict_type 字符串为 FK ID
    let dict_type_id = Self::resolve_dict_type_fk(state, &body.dict_type).await?;

    // dictType+dictValue 唯一性校验（按 FK ID，对齐 NestJS）
    let dup = sys_dict_data::Entity::find()
      .filter(sys_dict_data::Column::DictTypeId.eq(dict_type_id))
      .filter(sys_dict_data::Column::DictValue.eq(&body.dict_value))
      .count(&state.db_admin)
      .await
      .db_err()?;
    if dup > 0 {
      return Err(AppError::BadRequest("字典数据已存在（类型+键值重复）".into()));
    }

    let now = time_utils::now_utc();
    let model = sys_dict_data::ActiveModel {
      dict_type_id: Set(Some(dict_type_id)),
      dict_sort: Set(body.dict_sort),
      dict_label: Set(body.dict_label),
      dict_value: Set(body.dict_value),
      css_class: Set(body.css_class),
      list_class: Set(body.list_class),
      is_default: Set(body.is_default.unwrap_or_else(|| "N".to_string())),
      status: Set(body.status.unwrap_or_else(|| "0".to_string())),
      create_by: Set(Some(create_by.to_string())),
      update_by: Set(Some(create_by.to_string())),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(body.remark.or(Some(String::new()))),
      ..Default::default()
    };

    sys_dict_data::Entity::insert(model)
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  pub async fn data_update(
    state: &AppState,
    body: UpdateDictDataBody,
    update_by: &str,
  ) -> AppResult<()> {
    let item = sys_dict_data::Entity::find_by_id(body.dict_code)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::NotFound("字典数据不存在".into()))?;

    // 解析 dict_type（如有传入）
    let new_type_id = if let Some(ref dt) = body.dict_type {
      Some(Self::resolve_dict_type_fk(state, dt).await?)
    } else {
      None
    };

    // dictType+dictValue 唯一性校验（排除自身），按生效值
    let eff_type_id = new_type_id.unwrap_or_else(|| item.dict_type_id.unwrap_or(0));
    let eff_value = body.dict_value.clone().unwrap_or_else(|| item.dict_value.clone());
    let dup = sys_dict_data::Entity::find()
      .filter(sys_dict_data::Column::DictTypeId.eq(eff_type_id))
      .filter(sys_dict_data::Column::DictValue.eq(&eff_value))
      .filter(sys_dict_data::Column::DictCode.ne(body.dict_code))
      .count(&state.db_admin)
      .await
      .db_err()?;
    if dup > 0 {
      return Err(AppError::BadRequest("字典数据已存在（类型+键值重复）".into()));
    }

    let now = time_utils::now_utc();
    let mut active: sys_dict_data::ActiveModel = item.into();
    if let Some(id) = new_type_id {
      active.dict_type_id = Set(Some(id));
    }
    if let Some(label) = body.dict_label {
      active.dict_label = Set(label);
    }
    if let Some(value) = body.dict_value {
      active.dict_value = Set(value);
    }
    if body.dict_sort.is_some() {
      active.dict_sort = Set(body.dict_sort);
    }
    if body.css_class.is_some() {
      active.css_class = Set(body.css_class);
    }
    if body.list_class.is_some() {
      active.list_class = Set(body.list_class);
    }
    if let Some(is_default) = body.is_default {
      active.is_default = Set(is_default);
    }
    if let Some(status) = body.status {
      active.status = Set(status);
    }
    if body.remark.is_some() {
      active.remark = Set(body.remark);
    }
    active.update_by = Set(Some(update_by.to_string()));
    active.update_time = Set(now);

    active.update(&state.db_admin).await.db_err()?;
    Ok(())
  }

  pub async fn data_remove(state: &AppState, dict_codes: Vec<i64>) -> AppResult<()> {
    sys_dict_data::Entity::delete_many()
      .filter(sys_dict_data::Column::DictCode.is_in(dict_codes))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  // ========== refresh / option_select ==========

  // 清除所有字典类型缓存（SCAN + DEL，不用 KEYS 命令）
  pub async fn refresh_cache(state: &AppState) -> AppResult<()> {
    use tokio_stream::StreamExt;
    let pattern = redis_keys::sys_dict("*");
    let mut keys: Vec<String> = Vec::new();
    let mut stream = state.redis.next().scan_buffered(&pattern, Some(200), None);
    while let Some(result) = stream.next().await {
      let key: fred::types::Key = result.cache_err()?;
      keys.push(key.as_str_lossy().to_string());
    }
    if !keys.is_empty() {
      state.redis.del::<(), _>(keys).await.cache_err()?;
    }
    Ok(())
  }

  // 返回所有正常状态的字典类型（下拉选择用）
  pub async fn option_select(state: &AppState) -> AppResult<Vec<sys_dict_type::Model>> {
    sys_dict_type::Entity::find()
      .filter(sys_dict_type::Column::Status.eq("0"))
      .order_by_asc(sys_dict_type::Column::DictId)
      .all(&state.db_admin)
      .await
      .db_err()
  }
}
