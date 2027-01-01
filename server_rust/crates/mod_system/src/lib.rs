pub mod entities;

pub mod system_dto;

pub mod login_dto;
pub mod login_handler;
pub mod login_service;

pub mod sys_user_handler;
pub mod sys_user_service;
pub mod sys_ui_pref_service;

pub mod sys_role_handler;
pub mod sys_role_service;

pub mod sys_menu_handler;
pub mod sys_menu_service;

pub mod sys_dept_handler;
pub mod sys_dept_service;

pub mod sys_post_handler;
pub mod sys_post_service;

pub mod sys_dict_handler;
pub mod sys_dict_service;

pub mod sys_config_handler;
pub mod sys_config_service;

pub mod sys_notice_handler;
pub mod sys_notice_service;

pub mod login_log_service;
pub mod upload_handler;

pub mod i18n_handler;

use axum::routing::{delete, get, post, put};
use axum::{Extension, Router};

use qadmin_core::auth::{
  BusinessType, DataScopeOpt, Logical, RepeatSubmitOpt, RouteMetadata, log_op, log_op_no_req, log_op_no_resp, perm, perms,
};
use qadmin_infra::app_state::AppState;

pub(crate) async fn get_user_name(state: &AppState, user_id: i64) -> String {
  qadmin_middleware::auth_cache::get_admin_user_name(state, user_id).await
}

pub(crate) fn parse_user_agent(ua: &str) -> (String, String) {
  let result = woothee::parser::Parser::new().parse(ua);
  match result {
    Some(r) => (r.name.to_string(), r.os.to_string()),
    None => ("Unknown".to_string(), "Unknown".to_string()),
  }
}

pub fn public_routes(state: AppState) -> Router {
  Router::new()
    .route("/login", post(login_handler::login))
    .route("/logout", post(login_handler::logout))
    .route("/captchaImage", get(login_handler::captcha_image))
    .route(
      "/check-captcha-required",
      get(login_handler::check_captcha_required),
    )
    // i18n 文案接口（公开），对齐 NestJS I18nController
    .route("/system/i18n/langs", get(i18n_handler::langs))
    .route("/system/i18n/catalog/{lang}", get(i18n_handler::catalog))
    .route("/system/i18n/t", get(i18n_handler::translate))
    .with_state(state)
}

pub fn routes(state: AppState) -> Router {
  // 认证路由（需要登录，无需特定权限）
  let auth_routes = Router::new()
    .route("/getInfo", get(login_handler::get_info))
    .route("/session/heartbeat", post(login_handler::session_heartbeat))
    .route("/getRouters", get(login_handler::get_routers));

  // 用户管���
  let user_query = Router::new()
    .route("/system/user/list", get(sys_user_handler::list))
    .route("/system/user/{userId}", get(sys_user_handler::detail))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:user:query")),
      data_scope: Some(DataScopeOpt {
        dept_alias: "d".to_string(),
        user_alias: "user2".to_string(),
      }),
      ..Default::default()
    }));
  let user_add = Router::new()
    .route("/system/user", post(sys_user_handler::add))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:user:add")),
      log_option: Some(log_op("用户管理", BusinessType::Insert)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let user_edit = Router::new()
    .route("/system/user", put(sys_user_handler::update))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:user:edit")),
      log_option: Some(log_op("用户管理", BusinessType::Update)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let user_remove = Router::new()
    .route("/system/user/{userId}", delete(sys_user_handler::remove))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:user:remove")),
      log_option: Some(log_op("用户管理", BusinessType::Delete)),
      ..Default::default()
    }));

  // 获取岗位和角色选项（add 或 edit 任一权限）
  let user_get_options = Router::new()
    .route("/system/user", get(sys_user_handler::get_post_and_role))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perms(&["system:user:add", "system:user:edit"], Logical::Or)),
      ..Default::default()
    }));
  // 个人资料（无需特定权限，已登录即可）
  let user_profile_get =
    Router::new().route("/system/user/profile", get(sys_user_handler::profile));
  // 个人分页偏好（无需特定权限，已登录即可）；路径 4 段与 /system/user/{userId} 不冲突
  let user_pref = Router::new().route(
    "/system/user/pref/pagination",
    get(sys_user_handler::pagination_pref).put(sys_user_handler::update_pagination_pref),
  );
  let user_profile_update = Router::new()
    .route(
      "/system/user/profile",
      put(sys_user_handler::update_profile),
    )
    .route_layer(Extension(RouteMetadata {
      log_option: Some(log_op("用户管理", BusinessType::Update)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let user_update_self_pwd = Router::new()
    .route(
      "/system/user/profile/updatePwd",
      put(sys_user_handler::update_self_pwd),
    )
    .route_layer(Extension(RouteMetadata {
      log_option: Some(log_op("用户管理", BusinessType::Update)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let user_avatar = Router::new()
    .route(
      "/system/user/profile/avatar",
      post(sys_user_handler::avatar),
    )
    .route_layer(Extension(RouteMetadata {
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  // 重置密码
  let user_reset_pwd = Router::new()
    .route("/system/user/resetPwd", put(sys_user_handler::reset_pwd))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:user:resetPwd")),
      log_option: Some(log_op("用户管理", BusinessType::Update)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  // 用户角色分配
  let user_auth_role_query = Router::new()
    .route(
      "/system/user/authRole/{userId}",
      get(sys_user_handler::auth_role),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:user:edit")),
      ..Default::default()
    }));
  let user_auth_role_edit = Router::new()
    .route(
      "/system/user/authRole",
      put(sys_user_handler::update_auth_role),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:user:edit")),
      log_option: Some(log_op("用户管理", BusinessType::Update)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  // 更改用户状态
  let user_change_status = Router::new()
    .route(
      "/system/user/changeStatus",
      put(sys_user_handler::change_status),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:user:edit")),
      log_option: Some(log_op("用户管理", BusinessType::Update)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  // 导出/导入（占位）
  let user_export = Router::new()
    .route("/system/user/export", post(sys_user_handler::export))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:user:export")),
      log_option: Some(log_op_no_resp("用户管理", BusinessType::Export)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      data_scope: Some(DataScopeOpt {
        dept_alias: "d".to_string(),
        user_alias: "user2".to_string(),
      }),
      ..Default::default()
    }));
  let user_import = Router::new()
    .route(
      "/system/user/importTemplate",
      post(sys_user_handler::import_template),
    )
    .route(
      "/system/user/importData",
      post(sys_user_handler::import_data),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:user:import")),
      log_option: Some(log_op_no_req("用户管理", BusinessType::Import)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));

  // 角色管理
  let role_query = Router::new()
    .route("/system/role/list", get(sys_role_handler::list))
    .route("/system/role/{roleId}", get(sys_role_handler::detail))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:role:query")),
      ..Default::default()
    }));
  let role_add = Router::new()
    .route("/system/role", post(sys_role_handler::add))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:role:add")),
      log_option: Some(log_op("角色管理", BusinessType::Insert)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let role_edit = Router::new()
    .route("/system/role", put(sys_role_handler::update))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:role:edit")),
      log_option: Some(log_op("角色管理", BusinessType::Update)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let role_remove = Router::new()
    .route("/system/role/{roleId}", delete(sys_role_handler::remove))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:role:remove")),
      log_option: Some(log_op("角色管理", BusinessType::Delete)),
      ..Default::default()
    }));
  let role_data_scope = Router::new()
    .route("/system/role/dataScope", put(sys_role_handler::data_scope))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:role:edit")),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let role_change_status = Router::new()
    .route(
      "/system/role/changeStatus",
      put(sys_role_handler::change_status),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:role:edit")),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let role_export = Router::new()
    .route("/system/role/export", post(sys_role_handler::export))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:role:export")),
      log_option: Some(log_op_no_resp("角色管理", BusinessType::Export)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let role_auth_user_query = Router::new()
    .route(
      "/system/role/authUser/allocatedList",
      get(sys_role_handler::allocated_list),
    )
    .route(
      "/system/role/authUser/unallocatedList",
      get(sys_role_handler::unallocated_list),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:role:query")),
      ..Default::default()
    }));
  let role_auth_user_cancel = Router::new()
    .route(
      "/system/role/authUser/cancel",
      put(sys_role_handler::cancel_auth_user),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:role:edit")),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let role_auth_user_cancel_all = Router::new()
    .route(
      "/system/role/authUser/cancelAll",
      put(sys_role_handler::cancel_all_auth_user),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:role:edit")),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let role_auth_user_select_all = Router::new()
    .route(
      "/system/role/authUser/selectAll",
      put(sys_role_handler::select_all_auth_user),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:role:edit")),
      ..Default::default()
    }));

  // 菜单管理
  let menu_query = Router::new()
    .route("/system/menu/list", get(sys_menu_handler::list))
    .route("/system/menu/treeselect", get(sys_menu_handler::treeselect))
    .route(
      "/system/menu/list/exclude/{menuId}",
      get(sys_menu_handler::exclude_list),
    )
    .route(
      "/system/menu/roleMenuTreeselect/{roleId}",
      get(sys_menu_handler::role_menu_treeselect),
    )
    .route("/system/menu/{menuId}", get(sys_menu_handler::detail))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:menu:query")),
      ..Default::default()
    }));
  let menu_add = Router::new()
    .route("/system/menu", post(sys_menu_handler::add))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:menu:add")),
      log_option: Some(log_op("菜单管理", BusinessType::Insert)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let menu_edit = Router::new()
    .route("/system/menu", put(sys_menu_handler::update))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:menu:edit")),
      log_option: Some(log_op("菜单管理", BusinessType::Update)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let menu_remove = Router::new()
    .route("/system/menu/{menuId}", delete(sys_menu_handler::remove))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:menu:remove")),
      log_option: Some(log_op("菜单管理", BusinessType::Delete)),
      ..Default::default()
    }));

  // 部门管理
  let dept_query = Router::new()
    .route("/system/dept/list", get(sys_dept_handler::list))
    .route("/system/dept/treeselect", get(sys_dept_handler::treeselect))
    .route(
      "/system/dept/list/exclude/{deptId}",
      get(sys_dept_handler::exclude_list),
    )
    .route(
      "/system/dept/roleDeptTreeselect/{roleId}",
      get(sys_dept_handler::role_dept_treeselect),
    )
    .route("/system/dept/{deptId}", get(sys_dept_handler::detail))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:dept:query")),
      ..Default::default()
    }));
  let dept_add = Router::new()
    .route("/system/dept", post(sys_dept_handler::add))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:dept:add")),
      log_option: Some(log_op("部门管理", BusinessType::Insert)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let dept_edit = Router::new()
    .route("/system/dept", put(sys_dept_handler::update))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:dept:edit")),
      log_option: Some(log_op("部门管理", BusinessType::Update)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let dept_remove = Router::new()
    .route("/system/dept/{deptId}", delete(sys_dept_handler::remove))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:dept:remove")),
      log_option: Some(log_op("部门管理", BusinessType::Delete)),
      ..Default::default()
    }));

  // 岗位管理
  let post_query = Router::new()
    .route("/system/post/list", get(sys_post_handler::list))
    .route("/system/post/{postId}", get(sys_post_handler::detail))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:post:query")),
      ..Default::default()
    }));
  let post_add = Router::new()
    .route("/system/post", post(sys_post_handler::add))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:post:add")),
      log_option: Some(log_op("岗位管理", BusinessType::Insert)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let post_edit = Router::new()
    .route("/system/post", put(sys_post_handler::update))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:post:edit")),
      log_option: Some(log_op("岗位管理", BusinessType::Update)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let post_remove = Router::new()
    .route("/system/post/{postId}", delete(sys_post_handler::remove))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:post:remove")),
      log_option: Some(log_op("岗位管理", BusinessType::Delete)),
      ..Default::default()
    }));
  let post_export = Router::new()
    .route("/system/post/export", post(sys_post_handler::export))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:post:export")),
      log_option: Some(log_op_no_resp("岗位管理", BusinessType::Export)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));

  // 字典类型
  let dict_type_query = Router::new()
    .route("/system/dict/type/list", get(sys_dict_handler::type_list))
    .route(
      "/system/dict/type/optionselect",
      get(sys_dict_handler::option_select),
    )
    .route(
      "/system/dict/type/{dictId}",
      get(sys_dict_handler::type_detail),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:dict:query")),
      ..Default::default()
    }));
  let dict_type_add = Router::new()
    .route("/system/dict/type", post(sys_dict_handler::type_add))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:dict:add")),
      log_option: Some(log_op("字典类型", BusinessType::Insert)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let dict_type_edit = Router::new()
    .route("/system/dict/type", put(sys_dict_handler::type_update))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:dict:edit")),
      log_option: Some(log_op("字典类型", BusinessType::Update)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let dict_type_remove = Router::new()
    .route(
      "/system/dict/type/{dictId}",
      delete(sys_dict_handler::type_remove),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:dict:remove")),
      log_option: Some(log_op("字典类型", BusinessType::Delete)),
      ..Default::default()
    }));
  let dict_type_refresh = Router::new()
    .route(
      "/system/dict/type/refreshCache",
      delete(sys_dict_handler::refresh_cache),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:dict:remove")),
      log_option: Some(log_op("字典类型", BusinessType::Clean)),
      ..Default::default()
    }));
  let dict_type_export = Router::new()
    .route(
      "/system/dict/type/export",
      post(sys_dict_handler::export_dict_type),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:dict:export")),
      log_option: Some(log_op_no_resp("字典类型", BusinessType::Export)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));

  // 字典数据
  let dict_data_query = Router::new()
    .route("/system/dict/data/list", get(sys_dict_handler::data_list))
    .route(
      "/system/dict/data/type/{dictType}",
      get(sys_dict_handler::data_by_type),
    )
    .route(
      "/system/dict/data/{dictCode}",
      get(sys_dict_handler::data_detail),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:dict:query")),
      ..Default::default()
    }));
  let dict_data_add = Router::new()
    .route("/system/dict/data", post(sys_dict_handler::data_add))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:dict:add")),
      log_option: Some(log_op("字典数据", BusinessType::Insert)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let dict_data_edit = Router::new()
    .route("/system/dict/data", put(sys_dict_handler::data_update))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:dict:edit")),
      log_option: Some(log_op("字典数据", BusinessType::Update)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let dict_data_remove = Router::new()
    .route(
      "/system/dict/data/{dictCode}",
      delete(sys_dict_handler::data_remove),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:dict:remove")),
      log_option: Some(log_op("字典数据", BusinessType::Delete)),
      ..Default::default()
    }));
  let dict_data_export = Router::new()
    .route(
      "/system/dict/data/export",
      post(sys_dict_handler::export_dict_data),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:dict:export")),
      log_option: Some(log_op_no_resp("字典数据", BusinessType::Export)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));

  // 系统配置
  let config_query = Router::new()
    .route("/system/config/list", get(sys_config_handler::list))
    .route("/system/config/{configId}", get(sys_config_handler::detail))
    .route(
      "/system/config/configKey/{configKey}",
      get(sys_config_handler::by_key),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:config:query")),
      ..Default::default()
    }));
  let config_add = Router::new()
    .route("/system/config", post(sys_config_handler::add))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:config:add")),
      log_option: Some(log_op("系统配置", BusinessType::Insert)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let config_edit = Router::new()
    .route("/system/config", put(sys_config_handler::update))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:config:edit")),
      log_option: Some(log_op("系统配置", BusinessType::Update)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let config_remove = Router::new()
    .route(
      "/system/config/{configId}",
      delete(sys_config_handler::remove),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:config:remove")),
      log_option: Some(log_op("系统配置", BusinessType::Delete)),
      ..Default::default()
    }));
  let config_refresh = Router::new()
    .route(
      "/system/config/refreshCache",
      delete(sys_config_handler::refresh_cache),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:config:remove")),
      log_option: Some(log_op("系统配置", BusinessType::Clean)),
      ..Default::default()
    }));
  let config_export = Router::new()
    .route("/system/config/export", post(sys_config_handler::export))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:config:export")),
      log_option: Some(log_op_no_resp("系统配置", BusinessType::Export)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));

  // 通知公告
  let notice_query = Router::new()
    .route("/system/notice/list", get(sys_notice_handler::list))
    .route("/system/notice/{noticeId}", get(sys_notice_handler::detail))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:notice:query")),
      ..Default::default()
    }));
  let notice_add = Router::new()
    .route("/system/notice", post(sys_notice_handler::add))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:notice:add")),
      log_option: Some(log_op("通知公告", BusinessType::Insert)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let notice_edit = Router::new()
    .route("/system/notice", put(sys_notice_handler::update))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:notice:edit")),
      log_option: Some(log_op("通知公告", BusinessType::Update)),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));
  let notice_remove = Router::new()
    .route(
      "/system/notice/{noticeId}",
      delete(sys_notice_handler::remove),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("system:notice:remove")),
      log_option: Some(log_op("通知公告", BusinessType::Delete)),
      ..Default::default()
    }));

  // 通用功能（文件上传）
  let upload_routes = Router::new()
    .route("/common/upload", post(upload_handler::upload))
    .route("/common/uploads", post(upload_handler::uploads))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("common:upload:upload")),
      log_option: Some(log_op("文件上传", BusinessType::Other)),
      ..Default::default()
    }));

  // 合并所有路由
  auth_routes
    .merge(user_query)
    .merge(user_add)
    .merge(user_edit)
    .merge(user_remove)
    .merge(user_get_options)
    .merge(user_profile_get)
    .merge(user_pref)
    .merge(user_profile_update)
    .merge(user_update_self_pwd)
    .merge(user_avatar)
    .merge(user_reset_pwd)
    .merge(user_auth_role_query)
    .merge(user_auth_role_edit)
    .merge(user_change_status)
    .merge(user_export)
    .merge(user_import)
    .merge(role_query)
    .merge(role_add)
    .merge(role_edit)
    .merge(role_remove)
    .merge(role_data_scope)
    .merge(role_change_status)
    .merge(role_export)
    .merge(role_auth_user_query)
    .merge(role_auth_user_cancel)
    .merge(role_auth_user_cancel_all)
    .merge(role_auth_user_select_all)
    .merge(menu_query)
    .merge(menu_add)
    .merge(menu_edit)
    .merge(menu_remove)
    .merge(dept_query)
    .merge(dept_add)
    .merge(dept_edit)
    .merge(dept_remove)
    .merge(post_query)
    .merge(post_add)
    .merge(post_edit)
    .merge(post_remove)
    .merge(post_export)
    .merge(dict_type_query)
    .merge(dict_type_add)
    .merge(dict_type_edit)
    .merge(dict_type_remove)
    .merge(dict_type_refresh)
    .merge(dict_type_export)
    .merge(dict_data_query)
    .merge(dict_data_add)
    .merge(dict_data_edit)
    .merge(dict_data_remove)
    .merge(dict_data_export)
    .merge(config_query)
    .merge(config_add)
    .merge(config_edit)
    .merge(config_remove)
    .merge(config_refresh)
    .merge(config_export)
    .merge(notice_query)
    .merge(notice_add)
    .merge(notice_edit)
    .merge(notice_remove)
    .merge(upload_routes)
    .with_state(state)
}
