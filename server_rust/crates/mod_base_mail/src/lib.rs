pub mod entities;
pub mod handler;
pub mod sender;
pub mod service;

use axum::routing::{delete, get, post, put};
use axum::{Extension, Router};

use qadmin_core::auth::{perm, RouteMetadata};
use qadmin_infra::app_state::AppState;

// 邮件路由，对齐 NestJS MailController（/system/mail）
pub fn routes(state: AppState) -> Router {
  let meta = |p: &str| Extension(RouteMetadata { required_perms: Some(perm(p)), ..Default::default() });
  Router::new()
    // 账号
    .merge(Router::new().route("/system/mail/account/list", get(handler::account_list)).route_layer(meta("system:mail-account:query")))
    .merge(Router::new().route("/system/mail/account/enabled-list", get(handler::account_enabled_list)))
    .merge(Router::new().route("/system/mail/account/{id}", get(handler::account_detail)).route_layer(meta("system:mail-account:query")))
    .merge(Router::new().route("/system/mail/account", post(handler::add_account)).route_layer(meta("system:mail-account:add")))
    .merge(Router::new().route("/system/mail/account", put(handler::update_account)).route_layer(meta("system:mail-account:edit")))
    .merge(Router::new().route("/system/mail/account/{id}", delete(handler::delete_account)).route_layer(meta("system:mail-account:remove")))
    // 模板
    .merge(Router::new().route("/system/mail/template/list", get(handler::template_list)).route_layer(meta("system:mail-template:query")))
    .merge(Router::new().route("/system/mail/template/{id}", get(handler::template_detail)).route_layer(meta("system:mail-template:query")))
    .merge(Router::new().route("/system/mail/template", post(handler::add_template)).route_layer(meta("system:mail-template:add")))
    .merge(Router::new().route("/system/mail/template", put(handler::update_template)).route_layer(meta("system:mail-template:edit")))
    .merge(Router::new().route("/system/mail/template/{id}", delete(handler::delete_template)).route_layer(meta("system:mail-template:remove")))
    // 日志 / 发送
    .merge(Router::new().route("/system/mail/log/list", get(handler::log_list)).route_layer(meta("system:mail-log:query")))
    .merge(Router::new().route("/system/mail/send-test", post(handler::send_test)).route_layer(meta("system:mail-template:edit")))
    .with_state(state)
}
