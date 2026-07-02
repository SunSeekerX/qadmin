pub mod entities;
pub mod gen_handler;
pub mod gen_service;
pub mod gen_templates;
pub mod gen_utils;

use axum::routing::{delete, get, post, put};
use axum::{Extension, Router};

use qadmin_core::auth::{perm, RouteMetadata};
use qadmin_infra::app_state::AppState;

// 代码生成路由，对齐 NestJS GenController（/tool/gen）。权限字符 tool:gen:*
pub fn routes(state: AppState) -> Router {
  let meta = |p: &str| Extension(RouteMetadata { required_perms: Some(perm(p)), ..Default::default() });

  Router::new()
    .merge(Router::new().route("/tool/gen/list", get(gen_handler::list)).route_layer(meta("tool:gen:list")))
    .merge(Router::new().route("/tool/gen/db/list", get(gen_handler::db_list)).route_layer(meta("tool:gen:list")))
    .merge(Router::new().route("/tool/gen/preview/{tableId}", get(gen_handler::preview)).route_layer(meta("tool:gen:preview")))
    .merge(Router::new().route("/tool/gen/genCode/{tableName}", get(gen_handler::gen_code)).route_layer(meta("tool:gen:code")))
    .merge(Router::new().route("/tool/gen/synchDb/{tableName}", get(gen_handler::synch_db)).route_layer(meta("tool:gen:edit")))
    .merge(Router::new().route("/tool/gen/importTable", post(gen_handler::import_table)).route_layer(meta("tool:gen:import")))
    .merge(Router::new().route("/tool/gen", put(gen_handler::update)).route_layer(meta("tool:gen:edit")))
    .merge(Router::new().route("/tool/gen/{tableId}", delete(gen_handler::remove)).route_layer(meta("tool:gen:remove")))
    .merge(Router::new().route("/tool/gen/{tableId}", get(gen_handler::get_info)).route_layer(meta("tool:gen:query")))
    .with_state(state)
}
