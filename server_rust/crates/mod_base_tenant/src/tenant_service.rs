use fred::prelude::*;
use sea_orm::*;
use sea_orm::sea_query::Expr;

use qadmin_core::error::{AppError, AppResult, IntoCacheError, IntoDatabaseError};
use qadmin_core::i18n;
use qadmin_core::redis_keys;
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

use crate::entities::{parse_menu_ids, sys_tenant as tenant, PACKAGE_ID_SYSTEM};
use crate::package_service::PackageService;
use crate::tenant_dto::{CreateTenantBody, RegisterTenantBody, UpdateTenantBody};

pub struct TenantService;

impl TenantService {
  // 校验租户合法（存在/未停用/未过期），返回 i18n 业务错误。供 Guard、登录复用
  pub async fn valid_tenant(state: &AppState, tenant_id: i32) -> AppResult<()> {
    if tenant_id == PACKAGE_ID_SYSTEM {
      return Ok(()); // 系统租户（平台超管）始终合法
    }
    let t = tenant::Entity::find()
      .filter(tenant::Column::TenantId.eq(tenant_id))
      .filter(tenant::Column::DelFlag.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?;
    let Some(t) = t else {
      return Err(i18n::biz("TENANT_NOT_EXIST", None));
    };
    if t.status == "1" {
      return Err(i18n::biz(
        "TENANT_DISABLED",
        Some(vec![("name", t.name)]),
      ));
    }
    if let Some(expire) = t.expire_time
      && expire < time_utils::now_utc() {
        return Err(i18n::biz("TENANT_EXPIRED", Some(vec![("name", t.name)])));
      }
    Ok(())
  }

  // 租户套餐允许的菜单 id 列表；None=不限制（系统租户/平台超管），对齐 NestJS getTenantAllowedMenuIds
  pub async fn get_tenant_allowed_menu_ids(
    state: &AppState,
    tenant_id: i32,
  ) -> AppResult<Option<Vec<i32>>> {
    if tenant_id == PACKAGE_ID_SYSTEM {
      return Ok(None);
    }
    let tenant = tenant::Entity::find()
      .filter(tenant::Column::TenantId.eq(tenant_id))
      .filter(tenant::Column::DelFlag.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?;
    let Some(tenant) = tenant else {
      return Ok(Some(vec![]));
    };
    let pkg = PackageService::find_by_id(state, tenant.package_id).await?;
    Ok(Some(
      pkg.map(|p| parse_menu_ids(&p.menu_ids)).unwrap_or_default(),
    ))
  }

  // 全部启用租户编号（定时任务 tenantScope=1 按租户遍历用），对齐 NestJS getTenantIdList
  pub async fn get_tenant_id_list(state: &AppState) -> AppResult<Vec<i32>> {
    let rows = tenant::Entity::find()
      .select_only()
      .column(tenant::Column::TenantId)
      .filter(tenant::Column::DelFlag.eq("0"))
      .filter(tenant::Column::Status.eq("0"))
      .into_tuple::<i32>()
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok(rows)
  }

  // 启用租户列表（登录页下拉，公开）
  pub async fn get_simple_list(state: &AppState) -> AppResult<Vec<serde_json::Value>> {
    let rows = tenant::Entity::find()
      .filter(tenant::Column::DelFlag.eq("0"))
      .filter(tenant::Column::Status.eq("0"))
      .order_by_asc(tenant::Column::CreateTime)
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok(
      rows
        .into_iter()
        .map(|t| serde_json::json!({ "tenantId": t.tenant_id, "name": t.name }))
        .collect(),
    )
  }

  // 按绑定域名查启用租户编号（登录页自动定位，公开）
  pub async fn get_tenant_id_by_website(state: &AppState, website: &str) -> AppResult<Option<i32>> {
    if website.is_empty() {
      return Ok(None);
    }
    let t = tenant::Entity::find()
      .filter(tenant::Column::Website.eq(website))
      .filter(tenant::Column::DelFlag.eq("0"))
      .filter(tenant::Column::Status.eq("0"))
      .order_by_asc(tenant::Column::TenantId)
      .one(&state.db_admin)
      .await
      .db_err()?;
    Ok(t.map(|t| t.tenant_id))
  }

  // 按租户名查启用租户编号（公开）
  pub async fn get_tenant_id_by_name(state: &AppState, name: &str) -> AppResult<Option<i32>> {
    if name.is_empty() {
      return Ok(None);
    }
    let t = tenant::Entity::find()
      .filter(tenant::Column::Name.eq(name))
      .filter(tenant::Column::DelFlag.eq("0"))
      .filter(tenant::Column::Status.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?;
    Ok(t.map(|t| t.tenant_id))
  }

  pub async fn find_by_id(state: &AppState, tenant_id: i32) -> AppResult<Option<tenant::Model>> {
    tenant::Entity::find()
      .filter(tenant::Column::TenantId.eq(tenant_id))
      .filter(tenant::Column::DelFlag.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()
  }

  pub async fn list(
    state: &AppState,
    name: Option<&str>,
    status: Option<&str>,
    offset: u64,
    limit: u64,
  ) -> AppResult<(Vec<tenant::Model>, u64)> {
    let mut q = tenant::Entity::find().filter(tenant::Column::DelFlag.eq("0"));
    if let Some(n) = name.filter(|s| !s.is_empty()) {
      q = q.filter(tenant::Column::Name.contains(n));
    }
    if let Some(s) = status.filter(|s| !s.is_empty()) {
      q = q.filter(tenant::Column::Status.eq(s));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q
      .order_by_asc(tenant::Column::CreateTime)
      .offset(Some(offset))
      .limit(Some(limit))
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok((rows, total))
  }

  pub async fn count_by_package_id(state: &AppState, package_id: i32) -> AppResult<u64> {
    tenant::Entity::find()
      .filter(tenant::Column::PackageId.eq(package_id))
      .filter(tenant::Column::DelFlag.eq("0"))
      .count(&state.db_admin)
      .await
      .db_err()
  }

  // 新增租户：建租户 → 在租户号下建管理员角色+用户 → 回填 contactUserId
  // 租户自助注册，对齐 NestJS registerTenant：开关 + 图形验证码 + 注册套餐
  pub async fn register_tenant(state: &AppState, body: RegisterTenantBody) -> AppResult<i32> {
    // 1. 注册开关
    let enabled = Self::read_config(state, "tenant_register_enabled").await;
    if enabled != "true" && enabled != "1" && enabled != "Y" {
      return Err(AppError::BadRequest("租户注册未开放".into()));
    }
    // 2. 图形验证码（uuid+code），用后即删（对齐 login 校验）
    let captcha_key = redis_keys::captcha(&body.uuid);
    let stored: Option<String> = state.redis.get(&captcha_key).await.cache_err()?;
    let _: () = state.redis.del(&captcha_key).await.cache_err()?;
    match stored {
      Some(answer) if answer == body.code => {}
      _ => return Err(AppError::BadRequest("验证码错误".into())),
    }
    // 3. 注册套餐
    let pkg_str = Self::read_config(state, "tenant_register_package_id").await;
    let package_id: i32 = pkg_str.trim().parse().unwrap_or(0);
    if package_id <= 0 {
      return Err(AppError::BadRequest("租户注册套餐未配置".into()));
    }
    // 4. 建租户（含租户管理员），create_by 标记为 register
    let add = CreateTenantBody {
      name: body.name,
      contact_name: Some(body.contact_name.unwrap_or_default()),
      contact_mobile: Some(body.contact_mobile.unwrap_or_default()),
      website: None,
      status: Some("0".to_string()),
      package_id,
      expire_time: None,
      account_count: 0,
      username: body.username,
      password: body.password,
    };
    Self::create_tenant(state, add, "register").await
  }

  // 读 sys_config 值：先 Redis 缓存后 DB（对齐 ConfigService.by_key），缺失返回空串
  // tenant 模块不能依赖 mod_system（会循环），故直查 sys_config 表
  async fn read_config(state: &AppState, key: &str) -> String {
    let cache_key = redis_keys::sys_config(key);
    if let Ok(Some(v)) = state.redis.get::<Option<String>, _>(&cache_key).await {
      return v;
    }
    let stmt = Statement::from_sql_and_values(
      DatabaseBackend::MySql,
      "SELECT config_value FROM sys_config WHERE config_key = ? LIMIT 1",
      [key.into()],
    );
    state
      .db_admin
      .query_one_raw(stmt)
      .await
      .ok()
      .flatten()
      .and_then(|r| r.try_get::<String>("", "config_value").ok())
      .unwrap_or_default()
  }

  pub async fn create_tenant(state: &AppState, body: CreateTenantBody, create_by: &str) -> AppResult<i32> {
    Self::valid_name_duplicate(state, &body.name, 0).await?;
    if let Some(ref w) = body.website {
      Self::valid_website_duplicate(state, w, 0).await?;
    }
    let pkg = PackageService::valid_package(state, body.package_id).await?;
    let menu_ids = crate::entities::parse_menu_ids(&pkg.menu_ids);

    let now = time_utils::now_utc();
    let expire = body.expire_time.as_deref().and_then(parse_datetime);
    let model = tenant::ActiveModel {
      name: Set(body.name),
      contact_name: Set(body.contact_name.unwrap_or_default()),
      contact_mobile: Set(body.contact_mobile.unwrap_or_default()),
      // 空 website 写 NULL（唯一索引 uk_website 允许多个 NULL，非空唯一）
      website: Set(body.website.filter(|w| !w.is_empty())),
      status: Set(body.status.unwrap_or_else(|| "0".into())),
      package_id: Set(body.package_id),
      expire_time: Set(expire),
      account_count: Set(body.account_count),
      del_flag: Set("0".into()),
      create_time: Set(now),
      update_time: Set(now),
      create_by: Set(create_by.to_string()),
      update_by: Set(create_by.to_string()),
      remark: Set(Some(String::new())),
      ..Default::default()
    };
    let res = tenant::Entity::insert(model).exec(&state.db_admin).await.db_err()?;
    let tenant_id = res.last_insert_id;

    // 在新租户号下建 tenant_admin 角色+用户（原生 SQL，tenant_id 显式落库）
    let user_id = create_tenant_admin(state, tenant_id, &body.username, &body.password, create_by, &menu_ids).await?;

    tenant::Entity::update_many()
      .col_expr(tenant::Column::ContactUserId, Expr::value(user_id))
      .col_expr(tenant::Column::UpdateTime, Expr::value(time_utils::now_utc()))
      .filter(tenant::Column::TenantId.eq(tenant_id))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(tenant_id)
  }

  // 编辑租户；套餐变化时级联更新该租户角色权限
  pub async fn update_tenant(state: &AppState, body: UpdateTenantBody, update_by: &str) -> AppResult<()> {
    let old = Self::find_by_id(state, body.tenant_id)
      .await?
      .ok_or_else(|| AppError::BadRequest("租户不存在".into()))?;
    if old.package_id == PACKAGE_ID_SYSTEM {
      return Err(AppError::BadRequest("系统租户不允许修改".into()));
    }
    Self::valid_name_duplicate(state, &body.name, body.tenant_id).await?;
    if let Some(ref w) = body.website {
      Self::valid_website_duplicate(state, w, body.tenant_id).await?;
    }
    let pkg = PackageService::valid_package(state, body.package_id).await?;

    let now = time_utils::now_utc();
    let mut active: tenant::ActiveModel = old.clone().into();
    active.name = Set(body.name);
    active.contact_name = Set(body.contact_name.unwrap_or_default());
    active.contact_mobile = Set(body.contact_mobile.unwrap_or_default());
    // 空 website 写 NULL（唯一索引 uk_website 允许多个 NULL，非空唯一）
    active.website = Set(body.website.filter(|w| !w.is_empty()));
    if let Some(s) = body.status {
      active.status = Set(s);
    }
    active.package_id = Set(body.package_id);
    active.expire_time = Set(body.expire_time.as_deref().and_then(parse_datetime));
    active.account_count = Set(body.account_count);
    active.update_by = Set(update_by.to_string());
    active.update_time = Set(now);
    active.update(&state.db_admin).await.db_err()?;

    if old.package_id != body.package_id {
      let menu_ids = crate::entities::parse_menu_ids(&pkg.menu_ids);
      update_tenant_role_menu(state, body.tenant_id, &menu_ids).await?;
    }
    Ok(())
  }

  // 删除租户（系统租户禁删，软删 del_flag=2）
  pub async fn delete_tenant(state: &AppState, tenant_ids: Vec<i32>, update_by: &str) -> AppResult<()> {
    for id in &tenant_ids {
      if let Some(t) = Self::find_by_id(state, *id).await?
        && t.package_id == PACKAGE_ID_SYSTEM {
          return Err(AppError::BadRequest("系统租户不允许删除".into()));
        }
    }
    tenant::Entity::update_many()
      .col_expr(tenant::Column::DelFlag, Expr::value("2"))
      .col_expr(tenant::Column::UpdateBy, Expr::value(update_by))
      .col_expr(tenant::Column::UpdateTime, Expr::value(time_utils::now_utc()))
      .filter(tenant::Column::TenantId.is_in(tenant_ids))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  // 套餐菜单变更入口，供 package 级联调用：更新所有用该套餐的租户
  pub async fn on_package_menu_change(state: &AppState, package_id: i32, menu_ids: &[i32]) -> AppResult<()> {
    let tenants = tenant::Entity::find()
      .filter(tenant::Column::PackageId.eq(package_id))
      .filter(tenant::Column::DelFlag.eq("0"))
      .all(&state.db_admin)
      .await
      .db_err()?;
    for t in tenants {
      update_tenant_role_menu(state, t.tenant_id, menu_ids).await?;
    }
    Ok(())
  }

  async fn valid_name_duplicate(state: &AppState, name: &str, exclude_id: i32) -> AppResult<()> {
    let exist = tenant::Entity::find()
      .filter(tenant::Column::Name.eq(name))
      .filter(tenant::Column::DelFlag.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?;
    if let Some(t) = exist
      && t.tenant_id != exclude_id {
        return Err(AppError::BadRequest("租户名已存在，请更换".into()));
      }
    Ok(())
  }

  async fn valid_website_duplicate(state: &AppState, website: &str, exclude_id: i32) -> AppResult<()> {
    if website.is_empty() {
      return Ok(());
    }
    let exist = tenant::Entity::find()
      .filter(tenant::Column::Website.eq(website))
      .filter(tenant::Column::DelFlag.eq("0"))
      .one(&state.db_admin)
      .await
      .db_err()?;
    if let Some(t) = exist
      && t.tenant_id != exclude_id {
        return Err(AppError::BadRequest("该域名已被其他租户绑定，请更换".into()));
      }
    Ok(())
  }
}

// 解析时间字符串（业务时区时间字符串 → UTC naive）；失败返回 None
fn parse_datetime(s: &str) -> Option<chrono::NaiveDateTime> {
  for fmt in ["%Y-%m-%d %H:%M:%S", "%Y-%m-%dT%H:%M:%S"] {
    if let Ok(dt) = chrono::NaiveDateTime::parse_from_str(s, fmt) {
      return Some(dt);
    }
  }
  None
}

// 在指定租户号下建 tenant_admin 角色+用户（原生 SQL），返回用户 ID
// 对齐 NestJS createTenant 第 2 步；不依赖 mod_system，直接写 租户表
async fn create_tenant_admin(
  state: &AppState,
  tenant_id: i32,
  username: &str,
  password: &str,
  create_by: &str,
  menu_ids: &[i32],
) -> AppResult<i32> {
  let now = time_utils::now_utc();
  let db = &state.db_admin;
  let backend = db.get_database_backend();

  // 1. 建角色
  let role_sql = Statement::from_sql_and_values(
    backend,
    "INSERT INTO sys_role (role_name, role_key, role_sort, data_scope, menu_check_strictly, dept_check_strictly, status, del_flag, tenant_id, create_by, update_by, create_time, update_time) \
     VALUES ('租户管理员', 'tenant_admin', 0, '1', 1, 1, '0', '0', ?, ?, ?, ?, ?)",
    [tenant_id.into(), create_by.into(), create_by.into(), now.into(), now.into()],
  );
  let role_res = db.execute_raw(role_sql).await.db_err()?;
  let role_id = role_res.last_insert_id() as i32;

  for mid in menu_ids {
    let s = Statement::from_sql_and_values(
      backend,
      "INSERT INTO sys_role_menu (role_id, menu_id) VALUES (?, ?)",
      [role_id.into(), (*mid).into()],
    );
    db.execute_raw(s).await.db_err()?;
  }

  let hashed = qadmin_core::crypto::hash_bcrypt(password)
    .map_err(|e| AppError::Internal(e.into()))?;
  let user_sql = Statement::from_sql_and_values(
    backend,
    "INSERT INTO sys_user (user_name, nick_name, password, salt, status, del_flag, tenant_id, create_by, update_by, create_time, update_time) \
     VALUES (?, ?, ?, ?, '0', '0', ?, ?, ?, ?, ?)",
    [
      username.into(),
      username.into(),
      hashed.into(),
      "".into(),
      tenant_id.into(),
      create_by.into(),
      create_by.into(),
      now.into(),
      now.into(),
    ],
  );
  let user_res = db.execute_raw(user_sql).await.db_err()?;
  let user_id = user_res.last_insert_id() as i32;

  // 3. 用户-角色关联
  let ur_sql = Statement::from_sql_and_values(
    backend,
    "INSERT INTO sys_user_role (user_id, role_id) VALUES (?, ?)",
    [user_id.into(), role_id.into()],
  );
  db.execute_raw(ur_sql).await.db_err()?;

  Ok(user_id)
}

// 套餐菜单变更时级联更新某租户角色权限：tenant_admin 替换为套餐菜单，其他角色取交集
async fn update_tenant_role_menu(state: &AppState, tenant_id: i32, menu_ids: &[i32]) -> AppResult<()> {
  let db = &state.db_admin;
  let backend = db.get_database_backend();
  let allowed: std::collections::HashSet<i32> = menu_ids.iter().copied().collect();

  // 取该租户所有角色
  let rows = db
    .query_all_raw(Statement::from_sql_and_values(
      backend,
      "SELECT role_id, role_key FROM sys_role WHERE tenant_id = ? AND del_flag = '0'",
      [tenant_id.into()],
    ))
    .await
    .db_err()?;

  for row in rows {
    let role_id: i32 = row.try_get("", "role_id").unwrap_or(0);
    let role_key: String = row.try_get("", "role_key").unwrap_or_default();
    let new_menus: Vec<i32> = if role_key == "tenant_admin" {
      menu_ids.to_vec()
    } else {
      let existing = db
        .query_all_raw(Statement::from_sql_and_values(
          backend,
          "SELECT menu_id FROM sys_role_menu WHERE role_id = ?",
          [role_id.into()],
        ))
        .await
        .db_err()?;
      existing
        .into_iter()
        .filter_map(|r| r.try_get::<i32>("", "menu_id").ok())
        .filter(|m| allowed.contains(m))
        .collect()
    };
    db.execute_raw(Statement::from_sql_and_values(
      backend,
      "DELETE FROM sys_role_menu WHERE role_id = ?",
      [role_id.into()],
    ))
    .await
    .db_err()?;
    for m in new_menus {
      db.execute_raw(Statement::from_sql_and_values(
        backend,
        "INSERT INTO sys_role_menu (role_id, menu_id) VALUES (?, ?)",
        [role_id.into(), m.into()],
      ))
      .await
      .db_err()?;
    }
  }
  Ok(())
}
