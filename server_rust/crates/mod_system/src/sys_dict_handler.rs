use axum::extract::{Path, Query, State};
use axum::{Extension, Json};
use fred::prelude::*;
use validator::Validate;

use crate::entities::{sys_dict_data, sys_dict_type};
use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::redis_keys;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;

use crate::system_dto::*;
use crate::sys_dict_service::DictService;

// ========== dict_type ==========

pub async fn type_list(
  State(state): State<AppState>,
  qadmin_core::extract::QsQuery(query): qadmin_core::extract::QsQuery<DictTypeListQuery>,
) -> AppResult<ApiResponse<PageData<sys_dict_type::Model>>> {
  let result = DictService::type_list(&state, &query).await?;
  Ok(ApiResponse::success(result))
}

pub async fn type_detail(
  State(state): State<AppState>,
  Path(dict_id): Path<i64>,
) -> AppResult<ApiResponse<sys_dict_type::Model>> {
  let result = DictService::type_detail(&state, dict_id).await?;
  Ok(ApiResponse::success(result))
}

pub async fn type_add(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<CreateDictTypeBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let create_by = get_user_name(&state, user.user_id).await;
  DictService::type_add(&state, body, &create_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn type_update(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UpdateDictTypeBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let update_by = get_user_name(&state, user.user_id).await;
  DictService::type_update(&state, body, &update_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn type_remove(
  State(state): State<AppState>,
  Path(dict_ids): Path<String>,
) -> AppResult<ApiResponse<()>> {
  let ids: Vec<i64> = dict_ids
    .split(',')
    .filter_map(|s| s.trim().parse().ok())
    .collect();
  DictService::type_remove(&state, ids).await?;
  Ok(ApiResponse::ok())
}

// ========== dict_data ==========

pub async fn data_list(
  State(state): State<AppState>,
  Query(query): Query<DictDataListQuery>,
) -> AppResult<ApiResponse<PageData<sys_dict_data::Model>>> {
  if query.dict_type.as_ref().map_or(true, |s| s.is_empty()) {
    return Err(AppError::Validation("dictType 不能为空".to_string()));
  }
  let result = DictService::data_list(&state, &query).await?;
  Ok(ApiResponse::success(result))
}

pub async fn data_by_type(
  State(state): State<AppState>,
  Path(dict_type): Path<String>,
) -> AppResult<ApiResponse<Vec<sys_dict_data::Model>>> {
  let result = DictService::data_by_type(&state, &dict_type).await?;
  Ok(ApiResponse::success(result))
}

pub async fn data_detail(
  State(state): State<AppState>,
  Path(dict_code): Path<i64>,
) -> AppResult<ApiResponse<sys_dict_data::Model>> {
  let result = DictService::data_detail(&state, dict_code).await?;
  Ok(ApiResponse::success(result))
}

pub async fn data_add(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<CreateDictDataBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let create_by = get_user_name(&state, user.user_id).await;
  DictService::data_add(&state, body, &create_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn data_update(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UpdateDictDataBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let update_by = get_user_name(&state, user.user_id).await;
  DictService::data_update(&state, body, &update_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn data_remove(
  State(state): State<AppState>,
  Path(dict_codes): Path<String>,
) -> AppResult<ApiResponse<()>> {
  let ids: Vec<i64> = dict_codes
    .split(',')
    .filter_map(|s| s.trim().parse().ok())
    .collect();
  DictService::data_remove(&state, ids).await?;
  Ok(ApiResponse::ok())
}

// ========== refresh / export ==========

pub async fn refresh_cache(State(state): State<AppState>) -> AppResult<ApiResponse<()>> {
  DictService::refresh_cache(&state).await?;
  Ok(ApiResponse::ok())
}

pub async fn option_select(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<Vec<sys_dict_type::Model>>> {
  let result = DictService::option_select(&state).await?;
  Ok(ApiResponse::success(result))
}

pub async fn export_dict_type(
  State(state): State<AppState>,
  qadmin_core::extract::QsForm(query): qadmin_core::extract::QsForm<DictTypeListQuery>,
) -> Result<impl axum::response::IntoResponse, AppError> {
  let types = DictService::type_list_all(&state, &query).await?;
  let headers = &["字典ID", "字典名称", "字典类型", "状态"];
  let rows: Vec<Vec<String>> = types
    .iter()
    .map(|t| {
      vec![
        t.dict_id.to_string(),
        t.dict_name.clone(),
        t.dict_type.clone(),
        t.status.clone(),
      ]
    })
    .collect();
  let data = qadmin_core::excel::write_csv(headers, &rows);
  Ok(qadmin_core::excel::CsvDownload {
    filename: "dict_types.csv".to_string(),
    data,
  })
}

pub async fn export_dict_data(
  State(state): State<AppState>,
  qadmin_core::extract::QsForm(query): qadmin_core::extract::QsForm<DictDataListQuery>,
) -> Result<impl axum::response::IntoResponse, AppError> {
  let data_list = DictService::data_list_all(&state, &query).await?;
  let headers = &[
    "字典编码",
    "字典标签",
    "字典键值",
    "字典类型",
    "排序",
    "状态",
  ];
  let rows: Vec<Vec<String>> = data_list
    .iter()
    .map(|d| {
      vec![
        d.dict_code.to_string(),
        d.dict_label.clone(),
        d.dict_value.clone(),
        d.dict_type.clone(),
        d.dict_sort.map(|v| v.to_string()).unwrap_or_default(),
        d.status.clone(),
      ]
    })
    .collect();
  let data = qadmin_core::excel::write_csv(headers, &rows);
  Ok(qadmin_core::excel::CsvDownload {
    filename: "dict_data.csv".to_string(),
    data,
  })
}

async fn get_user_name(state: &AppState, user_id: i64) -> String {
  let key = redis_keys::admin_name(user_id);
  state
    .redis
    .get::<Option<String>, _>(&key)
    .await
    .unwrap_or(None)
    .unwrap_or_else(|| "admin".to_string())
}
