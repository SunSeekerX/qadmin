use axum::extract::{Multipart, Path, Query, State};
use axum::{Extension, Json};
use fred::prelude::*;
use validator::Validate;

use qadmin_core::auth::CurrentUser;
use qadmin_core::error::{AppError, AppResult};
use qadmin_core::redis_keys;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_infra::app_state::AppState;
use qadmin_middleware::data_scope::DataScopeSql;

use crate::sys_config_service::ConfigService;
use crate::sys_ui_pref_service::{parse_page_sizes, UiPrefService};
use crate::system_dto::{
  AuthRoleResult, UserChangeStatusBody, CreateUserBody, PostAndRoleResult, ProfileResult,
  ResetPwdBody, UpdateAuthRoleQuery, UpdatePaginationPrefBody, UpdateProfileBody, UpdateSelfPwdBody,
  UpdateUserBody, UserDetailResult, UserListQuery,
};
use crate::sys_user_service::{UserListItem, UserService};

pub async fn list(
  State(state): State<AppState>,
  _data_scope: Option<Extension<DataScopeSql>>,
  qadmin_core::extract::QsQuery(query): qadmin_core::extract::QsQuery<UserListQuery>,
) -> AppResult<ApiResponse<PageData<UserListItem>>> {
  let data_scope = _data_scope.as_ref().map(|ds| ds.0.0.as_str());
  let result = UserService::list(&state, &query, data_scope).await?;
  Ok(ApiResponse::success(result))
}

pub async fn detail(
  State(state): State<AppState>,
  Path(user_id): Path<i64>,
  data_scope: Option<Extension<DataScopeSql>>,
) -> AppResult<ApiResponse<UserDetailResult>> {
  let scope = data_scope.as_ref().map(|ds| ds.0.0.as_str());
  let result = UserService::detail(&state, user_id, scope).await?;
  Ok(ApiResponse::success(result))
}

pub async fn add(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<CreateUserBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let create_by = get_user_name(&state, user.user_id).await;
  UserService::add(&state, body, &create_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn update(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UpdateUserBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;

  let update_by = get_user_name(&state, user.user_id).await;
  UserService::update(&state, body, &update_by).await?;
  Ok(ApiResponse::ok())
}

pub async fn remove(
  State(state): State<AppState>,
  Path(user_ids): Path<String>,
) -> AppResult<ApiResponse<()>> {
  let ids: Vec<i64> = user_ids
    .split(',')
    .filter_map(|s| s.trim().parse().ok())
    .collect();
  UserService::remove(&state, ids).await?;
  Ok(ApiResponse::ok())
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

// 1. GET /system/user - 获取岗位和角色选项
pub async fn get_post_and_role(
  State(state): State<AppState>,
) -> AppResult<ApiResponse<PostAndRoleResult>> {
  let result = UserService::get_post_and_role(&state).await?;
  Ok(ApiResponse::success(result))
}

// 2. GET /system/user/profile - 获取个人资料
pub async fn profile(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
) -> AppResult<ApiResponse<ProfileResult>> {
  let result = UserService::profile(&state, user.user_id).await?;
  Ok(ApiResponse::success(result))
}

// 3. PUT /system/user/profile - 更新个人资料
pub async fn update_profile(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UpdateProfileBody>,
) -> AppResult<ApiResponse<()>> {
  UserService::update_profile(&state, user.user_id, body).await?;
  Ok(ApiResponse::ok())
}

// 4. PUT /system/user/profile/updatePwd - 更改自己的密码
pub async fn update_self_pwd(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UpdateSelfPwdBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;
  UserService::update_self_pwd(&state, user.user_id, body).await?;
  Ok(ApiResponse::ok())
}

// 5. POST /system/user/profile/avatar - 上传头像（保存路径）
pub async fn avatar(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  mut multipart: Multipart,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let field = multipart
    .next_field()
    .await
    .map_err(|e| AppError::BadRequest(format!("读取头像文件失败: {e}")))?
    .ok_or_else(|| AppError::BadRequest("未找到头像文件".into()))?;
  let upload = crate::upload_handler::save_field(field, &state.config.app.upload_path).await?;
  UserService::update_avatar(&state, user.user_id, &upload.file_name).await?;
  Ok(ApiResponse::success(serde_json::json!({
      "imgUrl": upload.file_name,
  })))
}

// 6. PUT /system/user/resetPwd - 管理员重置密码
pub async fn reset_pwd(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<ResetPwdBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;
  let update_by = get_user_name(&state, user.user_id).await;
  UserService::reset_pwd(&state, body.user_id, &body.password, &update_by).await?;
  Ok(ApiResponse::ok())
}

// 7. GET /system/user/authRole/:userId - 查询用户被分配的角色
pub async fn auth_role(
  State(state): State<AppState>,
  Path(user_id): Path<i64>,
) -> AppResult<ApiResponse<AuthRoleResult>> {
  let result = UserService::auth_role(&state, user_id).await?;
  Ok(ApiResponse::success(result))
}

// 8. PUT /system/user/authRole - 给用户分配角色
pub async fn update_auth_role(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Query(query): Query<UpdateAuthRoleQuery>,
) -> AppResult<ApiResponse<()>> {
  let role_ids: Vec<i64> = query
    .role_ids
    .split(',')
    .filter_map(|s| s.trim().parse().ok())
    .collect();
  let update_by = get_user_name(&state, user.user_id).await;
  UserService::update_auth_role(&state, query.user_id, role_ids, &update_by).await?;
  Ok(ApiResponse::ok())
}

// 9. PUT /system/user/changeStatus - 更改用户状态
pub async fn change_status(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UserChangeStatusBody>,
) -> AppResult<ApiResponse<()>> {
  let update_by = get_user_name(&state, user.user_id).await;
  UserService::change_status(&state, body.user_id, &body.status, &update_by).await?;
  Ok(ApiResponse::ok())
}

// 10. POST /system/user/export
pub async fn export(
  State(state): State<AppState>,
  data_scope: Option<Extension<DataScopeSql>>,
  qadmin_core::extract::QsForm(query): qadmin_core::extract::QsForm<UserListQuery>,
) -> Result<impl axum::response::IntoResponse, AppError> {
  let scope = data_scope.as_ref().map(|ds| ds.0 .0.as_str());
  let users = UserService::list_all(&state, &query, scope).await?;
  let headers = &[
    "用户ID",
    "用户名",
    "昵称",
    "邮箱",
    "手机号",
    "状态",
    "创建时间",
  ];
  let rows: Vec<Vec<String>> = users
    .iter()
    .map(|u| {
      vec![
        u.user_id.to_string(),
        u.user_name.clone(),
        u.nick_name.clone(),
        u.email.clone().unwrap_or_default(),
        u.phonenumber.clone().unwrap_or_default(),
        u.status.clone(),
        qadmin_core::time_utils::format_biz_time(&u.create_time),
      ]
    })
    .collect();
  let data = qadmin_core::excel::write_csv(headers, &rows);
  Ok(qadmin_core::excel::CsvDownload {
    filename: "users.csv".to_string(),
    data,
  })
}

// 11. POST /system/user/importTemplate
pub async fn import_template() -> Result<impl axum::response::IntoResponse, AppError> {
  let headers = &[
    "用户名",
    "昵称",
    "邮箱",
    "手机号",
    "密码",
    "状态(0正常 1停用)",
  ];
  let data = qadmin_core::excel::write_csv(headers, &[]);
  Ok(qadmin_core::excel::CsvDownload {
    filename: "user_import_template.csv".to_string(),
    data,
  })
}

// 12. POST /system/user/importData
pub async fn import_data(
  State(state): State<AppState>,
  mut multipart: axum::extract::Multipart,
) -> Result<impl axum::response::IntoResponse, AppError> {
  use sea_orm::ActiveValue::Set;

  let mut imported = 0u32;
  while let Some(field) = multipart
    .next_field()
    .await
    .map_err(|e| AppError::BadRequest(format!("读取上传文件失败: {e}")))?
  {
    let data = field
      .bytes()
      .await
      .map_err(|e| AppError::BadRequest(format!("读取文件内容失败: {e}")))?;
    let content = String::from_utf8_lossy(&data);
    let mut lines = content.lines();
    // 跳过 BOM + 表头
    let header = lines.next().unwrap_or("");
    let header = header.trim_start_matches('\u{FEFF}');
    let _ = header; // 可以做列校验

    for line in lines {
      let cols: Vec<&str> = line.split(',').collect();
      if cols.len() < 4 {
        continue;
      }
      let user_name = cols[0].trim().to_string();
      let nick_name = cols[1].trim().to_string();
      let email = cols.get(2).map(|s| s.trim().to_string());
      let phone = cols.get(3).map(|s| s.trim().to_string());
      let password = cols.get(4).map(|s| s.trim()).unwrap_or("123456");
      let status = cols
        .get(5)
        .map(|s| s.trim().to_string())
        .unwrap_or_else(|| "0".to_string());

      if user_name.is_empty() {
        continue;
      }

      let hashed = qadmin_core::crypto::hash_bcrypt(password)
        .map_err(|e| AppError::Internal(e.into()))?;

      let model = crate::entities::sys_user::ActiveModel {
        user_name: Set(user_name),
        nick_name: Set(nick_name),
        email: Set(email),
        phonenumber: Set(phone),
        password: Set(hashed),
        salt: Set(String::new()),
        status: Set(status),
        create_time: Set(qadmin_core::time_utils::now_utc()),
        update_time: Set(qadmin_core::time_utils::now_utc()),
        ..Default::default()
      };
      match sea_orm::ActiveModelTrait::insert(model, &state.db_admin).await {
        Ok(_) => imported += 1,
        Err(e) => tracing::warn!("导入用户失败: {e}"),
      }
    }
    break; // 只处理第一个文件
  }
  Ok(axum::Json(
    serde_json::json!({ "code": 200, "msg": format!("成功导入 {imported} 条用户") }),
  ))
}

// 个人分页偏好（挡位配置 + 各位置选择的 pageSize），登录即可访问，对齐 NestJS paginationPref
pub async fn pagination_pref(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
) -> AppResult<ApiResponse<serde_json::Value>> {
  let config_value = ConfigService::by_key(&state, "pagination_page_sizes_admin")
    .await
    .unwrap_or_default();
  let page_sizes = parse_page_sizes(&config_value);
  let pagination = UiPrefService::get_pagination(&state, user.user_id as i32).await?;
  Ok(ApiResponse::success(serde_json::json!({
    "pageSizes": page_sizes,
    "pagination": pagination,
  })))
}

// 保存个人某位置选择的 pageSize
pub async fn update_pagination_pref(
  State(state): State<AppState>,
  Extension(user): Extension<CurrentUser>,
  Json(body): Json<UpdatePaginationPrefBody>,
) -> AppResult<ApiResponse<()>> {
  body
    .validate()
    .map_err(|e| AppError::Validation(e.to_string()))?;
  UiPrefService::set_pagination(&state, user.user_id as i32, &body.key, body.size).await?;
  Ok(ApiResponse::ok())
}
