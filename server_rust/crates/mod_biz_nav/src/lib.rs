pub mod entities;
pub mod nav_dto;
pub mod nav_handler;
pub mod nav_service;
pub mod url_check;

use axum::routing::{delete, get, post, put};
use axum::{Extension, Router};

use qadmin_core::auth::{RouteMetadata, perm};
use qadmin_infra::app_state::AppState;

// 公开路由：前端展示数据（对齐 NestJS NavController @Public() /nav/data）
pub fn public_routes(state: AppState) -> Router {
  Router::new()
    .route("/nav/data", get(nav_handler::get_nav_data))
    .with_state(state)
}

// 认证路由：导航 CRUD（前端按钮已按 biz:nav:* 鉴权，后端对齐写接口加权限）
pub fn routes(state: AppState) -> Router {
  // 读：登录态即可（GET 列表/详情、通用工具）
  let read_routes = Router::new()
    .route("/nav/categories", get(nav_handler::get_categories_paging))
    .route("/nav/categories/{id}", get(nav_handler::get_category_by_id))
    .route(
      "/nav/categories/{id}/websites",
      get(nav_handler::get_websites_by_category),
    )
    .route(
      "/nav/categories/{id}/websites/paging",
      get(nav_handler::get_websites_by_category_paging),
    )
    .route("/nav/websites", get(nav_handler::get_websites))
    .route("/nav/websites/{id}", get(nav_handler::get_website_by_id))
    .route("/nav/check-url", get(nav_handler::check_url))
    .route("/nav/favicon", get(nav_handler::get_favicon));

  // 新增：biz:nav:add
  let add_routes = Router::new()
    .route("/nav/categories", post(nav_handler::create_category))
    .route("/nav/websites", post(nav_handler::create_website))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("biz:nav:add")),
      ..Default::default()
    }));

  // 修改：biz:nav:edit
  let edit_routes = Router::new()
    .route("/nav/categories/{id}", put(nav_handler::update_category))
    .route("/nav/categories/{id}/sort", put(nav_handler::update_category_sort))
    .route("/nav/websites/{id}", put(nav_handler::update_website))
    .route("/nav/websites/{id}/sort", put(nav_handler::update_website_sort))
    .route("/nav/{type}/{id}/sort", put(nav_handler::update_sort_compat))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("biz:nav:edit")),
      ..Default::default()
    }));

  // 删除：biz:nav:remove
  let remove_routes = Router::new()
    .route("/nav/categories", delete(nav_handler::bulk_delete_categories))
    .route("/nav/categories/{id}", delete(nav_handler::delete_category))
    .route("/nav/websites", delete(nav_handler::bulk_delete_websites))
    .route("/nav/websites/{id}", delete(nav_handler::delete_website))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("biz:nav:remove")),
      ..Default::default()
    }));

  read_routes
    .merge(add_routes)
    .merge(edit_routes)
    .merge(remove_routes)
    .with_state(state)
}
