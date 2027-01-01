pub mod entities;
pub mod proxy_dto;
pub mod proxy_group_service;
pub mod proxy_handler;
pub mod proxy_health_service;
pub mod proxy_pool_ch;
pub mod proxy_pool_core;
pub mod proxy_pool_sync;
pub mod proxy_pool_timers;
pub mod proxy_service;
pub mod proxy_stats_handler;
pub mod proxy_stress_service;
pub mod redis_keys;
pub mod tls_profile_handler;
pub mod tls_profile_sync;

use axum::routing::{delete, get, post, put};
use axum::{Extension, Router};

use qadmin_core::auth::{BusinessType, RouteMetadata, log_op, perm, public};
use qadmin_infra::app_state::AppState;

pub fn routes(state: AppState, proxy_pool: std::sync::Arc<proxy_pool_sync::ProxyPoolState>) -> Router {
  // 读路由：仅需登录（JWT），无权限要求（对齐 nav：控制器无 @RequiresPermissions）
  // POST /proxy/groups/batch 为 getter 语义，归入读路由
  let read_routes = Router::new()
    .route("/proxy/init", get(proxy_handler::init))
    .route("/proxy/route-stats", get(proxy_handler::route_stats))
    .route("/proxy/list", get(proxy_handler::list))
    .route(
      "/proxy/stress-test/tasks",
      get(proxy_handler::stress_test_tasks),
    )
    .route(
      "/proxy/stress-test/targets",
      get(proxy_handler::stress_test_targets),
    )
    .route(
      "/proxy/config/health-check",
      get(proxy_handler::get_health_check_config),
    )
    .route(
      "/proxy/config/transport",
      get(tls_profile_handler::get_transport_config),
    )
    .route("/proxy/group/list", get(proxy_handler::list_groups))
    .route(
      "/proxy/groups/batch",
      post(proxy_handler::get_proxies_groups),
    )
    .route(
      "/proxy/stats/dashboard",
      get(proxy_stats_handler::dashboard),
    )
    .route(
      "/proxy/stats/switch-logs",
      get(proxy_stats_handler::switch_logs),
    )
    .route("/proxy/tls-profiles/list", get(tls_profile_handler::list))
    .route(
      "/proxy/tls-profiles/{id}",
      get(tls_profile_handler::get_by_id),
    )
    .route("/proxy/{id}", get(proxy_handler::get_by_id))
    .route("/proxy/{id}/context-stats", get(proxy_handler::context_stats))
    .route(
      "/proxy/{id}/health-history",
      get(proxy_handler::get_health_history),
    )
    .route("/proxy/{id}/groups", get(proxy_handler::get_proxy_groups))
    .route(
      "/proxy/{id}/latency-trend",
      get(proxy_stats_handler::latency_trend),
    )
    .route(
      "/proxy/{id}/context-history",
      get(proxy_stats_handler::context_history),
    )
    .route_layer(Extension(RouteMetadata::default()));

  // 新增（biz:proxy:add）：带 Insert 操作日志
  let add_routes = Router::new()
    .route("/proxy/group", post(proxy_handler::create_group))
    .route("/proxy/tls-profiles", post(tls_profile_handler::create))
    .route("/proxy", post(proxy_handler::create))
    .route("/proxy/batch", post(proxy_handler::create_many))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("biz:proxy:add")),
      log_option: Some(log_op("代理池管理", BusinessType::Insert)),
      ..Default::default()
    }));

  // 修改/操作类（biz:proxy:edit）：原 check_routes 无操作日志的部分
  let edit_action_routes = Router::new()
    .route(
      "/proxy/health-check/all",
      post(proxy_handler::health_check_all),
    )
    .route("/proxy/batch-check", post(proxy_handler::batch_check_urls))
    .route(
      "/proxy/stress-test/stop/{taskId}",
      post(proxy_handler::stress_test_stop),
    )
    .route(
      "/proxy/{id}/health-check",
      post(proxy_handler::health_check),
    )
    .route(
      "/proxy/{id}/quality-check",
      post(proxy_handler::quality_check),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("biz:proxy:edit")),
      ..Default::default()
    }));

  // 修改类（biz:proxy:edit）：原 create_routes/update_routes 带操作日志的部分
  // POST /proxy/stress-test 与 POST /proxy/tls-profiles/test 原带 Insert 日志，PUT 系列原带 Update 日志
  let edit_insert_log_routes = Router::new()
    .route("/proxy/stress-test", post(proxy_handler::stress_test_start))
    .route(
      "/proxy/tls-profiles/test",
      post(tls_profile_handler::test_profile),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("biz:proxy:edit")),
      log_option: Some(log_op("代理池管理", BusinessType::Insert)),
      ..Default::default()
    }));

  let edit_update_log_routes = Router::new()
    .route(
      "/proxy/config/health-check",
      put(proxy_handler::update_health_check_config),
    )
    .route(
      "/proxy/config/transport",
      put(tls_profile_handler::update_transport_config),
    )
    .route("/proxy/group/{id}", put(proxy_handler::update_group))
    .route(
      "/proxy/tls-profiles/{id}",
      put(tls_profile_handler::update),
    )
    .route("/proxy/{id}", put(proxy_handler::update))
    .route("/proxy/{id}/groups", put(proxy_handler::set_proxy_groups))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("biz:proxy:edit")),
      log_option: Some(log_op("代理池管理", BusinessType::Update)),
      ..Default::default()
    }));

  // 删除（biz:proxy:remove）：带 Delete 操作日志
  let remove_routes = Router::new()
    .route("/proxy/batch/{ids}", delete(proxy_handler::delete_many))
    .route("/proxy/group/{id}", delete(proxy_handler::delete_group))
    .route(
      "/proxy/tls-profiles/{id}",
      delete(tls_profile_handler::delete),
    )
    .route("/proxy/{id}", delete(proxy_handler::delete))
    .route(
      "/proxy/{id}/health-history",
      delete(proxy_handler::clear_health_history),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("biz:proxy:remove")),
      log_option: Some(log_op("代理池管理", BusinessType::Delete)),
      ..Default::default()
    }));

  let public_routes = Router::new()
    .route(
      "/proxy/stress-test/stream/{taskId}",
      get(proxy_handler::stress_test_stream),
    )
    .route_layer(Extension(public()));

  read_routes
    .merge(add_routes)
    .merge(edit_action_routes)
    .merge(edit_insert_log_routes)
    .merge(edit_update_log_routes)
    .merge(remove_routes)
    .merge(public_routes)
    .layer(Extension(proxy_pool))
    .with_state(state)
}
