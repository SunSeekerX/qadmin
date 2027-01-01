pub mod entities;

pub mod monitor_dto;
pub mod go_memory;

pub mod mon_log_handler;
pub mod mon_log_service;

pub mod mon_online_service;

pub mod mon_job_handler;
pub mod mon_job_scheduler;
pub mod mon_job_service;

pub mod mon_dashboard_handler;
pub mod mon_dashboard_stream;
pub mod mon_dashboard_service;
pub mod mon_server_handler;

pub mod mon_cache_handler;
pub mod mon_cache_service;

pub mod mon_database_handler;
pub mod mon_database_service;
pub mod mysql_schema_diff;

pub mod mon_worker_handler;
pub mod mon_worker_service;
pub mod mon_diagnostics_handler;

pub mod mon_resource_handler;
pub mod mon_resource_service;

pub mod mon_redis_timing;

use axum::routing::{delete, get, post, put};
use axum::{Extension, Router};

use qadmin_core::auth::{BusinessType, Logical, RouteMetadata, log_op, log_op_no_resp, perm, public, roles};
use qadmin_infra::app_state::AppState;

pub(crate) fn parse_redis_info_value(info: &str, key: &str) -> String {
  for line in info.lines() {
    let line = line.trim();
    if let Some(rest) = line.strip_prefix(key) {
      if let Some(val) = rest.strip_prefix(':') {
        return val.trim().to_string();
      }
    }
  }
  String::new()
}

pub(crate) async fn lock_try_acquire(redis: &fred::clients::Pool, lock_key: &str, ttl_ms: i64) -> Option<String> {
  use fred::interfaces::KeysInterface;
  use fred::types::{Expiration, SetOptions};
  let token = format!("{:032x}", rand::random::<u128>());
  let ok: bool = redis
    .set(lock_key, &token, Some(Expiration::PX(ttl_ms)), Some(SetOptions::NX), false)
    .await
    .unwrap_or(false);
  if ok { Some(token) } else { None }
}

pub fn routes(state: AppState) -> Router {
  let go_memory_read = Router::new()
    .route("/monitor/go_memory/config", get(go_memory::get_config))
    .route_layer(Extension(RouteMetadata { required_roles: Some(roles(&["admin"], Logical::Or)), ..Default::default() }));
  let go_memory_write = Router::new()
    .route("/monitor/go_memory/config", put(go_memory::save_config))
    .route_layer(Extension(RouteMetadata {
      required_roles: Some(roles(&["admin"], Logical::Or)),
      log_option: Some(log_op("Go 内存软上限", BusinessType::Update)),
      ..Default::default()
    }));
  // 操作日志
  let oper_log_query = Router::new()
    .route("/monitor/operlog/list", get(mon_log_handler::oper_list))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:operlog:query")),
      ..Default::default()
    }));
  let oper_log_remove = Router::new()
    .route(
      "/monitor/operlog/clean",
      delete(mon_log_handler::oper_clean),
    )
    .route(
      "/monitor/operlog/{operIds}",
      delete(mon_log_handler::oper_remove),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:operlog:remove")),
      log_option: Some(log_op("操作日志", BusinessType::Delete)),
      ..Default::default()
    }));
  let oper_log_export = Router::new()
    .route(
      "/monitor/operlog/export",
      post(mon_log_handler::oper_export),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:operlog:export")),
      log_option: Some(log_op_no_resp("操作日志", BusinessType::Export)),
      ..Default::default()
    }));

  // 登录日志
  let login_log_query = Router::new()
    .route("/monitor/logininfor/list", get(mon_log_handler::login_list))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:logininfor:query")),
      ..Default::default()
    }));
  let login_log_remove = Router::new()
    .route(
      "/monitor/logininfor/clean",
      delete(mon_log_handler::login_clean),
    )
    .route(
      "/monitor/logininfor/{infoIds}",
      delete(mon_log_handler::login_remove),
    )
    .route(
      "/monitor/logininfor/unlock/{userName}",
      get(mon_log_handler::login_unlock),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:logininfor:remove")),
      log_option: Some(log_op("登录日志", BusinessType::Delete)),
      ..Default::default()
    }));
  let login_log_export = Router::new()
    .route(
      "/monitor/logininfor/export",
      post(mon_log_handler::login_export),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:logininfor:export")),
      log_option: Some(log_op_no_resp("登录日志", BusinessType::Export)),
      ..Default::default()
    }));

  // 在线用户
  let online_query = Router::new()
    .route("/monitor/online/list", get(mon_online_service::list_handler))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:online:query")),
      ..Default::default()
    }));
  let online_force = Router::new()
    .route(
      "/monitor/online/{tokenId}",
      delete(mon_online_service::force_logout_handler),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:online:forceLogout")),
      log_option: Some(log_op("在线用户", BusinessType::Other)),
      ..Default::default()
    }));

  // 定时任务
  let job_query = Router::new()
    .route("/monitor/job/list", get(mon_job_handler::list))
    .route("/monitor/job/{jobId}", get(mon_job_handler::detail))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:job:query")),
      ..Default::default()
    }));
  let job_add = Router::new()
    .route("/monitor/job", post(mon_job_handler::add))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:job:add")),
      log_option: Some(log_op("定时任务", BusinessType::Insert)),
      ..Default::default()
    }));
  let job_edit = Router::new()
    .route("/monitor/job", put(mon_job_handler::update))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:job:edit")),
      log_option: Some(log_op("定时任务", BusinessType::Update)),
      ..Default::default()
    }));
  let job_remove = Router::new()
    .route("/monitor/job/{jobId}", delete(mon_job_handler::remove))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:job:remove")),
      log_option: Some(log_op("定时任务", BusinessType::Delete)),
      ..Default::default()
    }));
  let job_status = Router::new()
    .route(
      "/monitor/job/changeStatus",
      put(mon_job_handler::change_status),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:job:changeStatus")),
      log_option: Some(log_op("定时任务", BusinessType::Update)),
      ..Default::default()
    }));
  let job_run = Router::new()
    .route("/monitor/job/run", put(mon_job_handler::run))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:job:edit")),
      log_option: Some(log_op("定时任务", BusinessType::Update)),
      ..Default::default()
    }));
  let job_export = Router::new()
    .route("/monitor/job/export", post(mon_job_handler::export))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:job:export")),
      log_option: Some(log_op_no_resp("定时任务", BusinessType::Export)),
      ..Default::default()
    }));
  let job_log_query = Router::new()
    .route("/monitor/jobLog/list", get(mon_job_handler::job_log_list))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:job:query")),
      ..Default::default()
    }));
  let job_log_remove = Router::new()
    .route("/monitor/jobLog/clean", delete(mon_job_handler::job_log_clean))
    .route(
      "/monitor/jobLog/{jobLogIds}",
      delete(mon_job_handler::job_log_remove),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:job:remove")),
      log_option: Some(log_op("调度日志", BusinessType::Delete)),
      ..Default::default()
    }));
  let job_log_export = Router::new()
    .route("/monitor/jobLog/export", post(mon_job_handler::job_log_export))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:job:export")),
      log_option: Some(log_op_no_resp("调度日志", BusinessType::Export)),
      ..Default::default()
    }));

  // 数据库浏览
  let database_query = Router::new()
    .route("/monitor/database/schema-diff", get(mon_database_handler::schema_diff))
    .route(
      "/monitor/database/tables",
      get(mon_database_handler::tables),
    )
    .route(
      "/monitor/database/size",
      get(mon_database_handler::database_size),
    )
    .route(
      "/monitor/database/columns/{tableName}",
      get(mon_database_handler::columns),
    )
    .route(
      "/monitor/database/indexes/{tableName}",
      get(mon_database_handler::indexes),
    )
    .route(
      "/monitor/database/data/{tableName}",
      get(mon_database_handler::data),
    )
    .route(
      "/monitor/database/create-sql/{tableName}",
      get(mon_database_handler::create_sql),
    )
    // 数据库行浏览=全库读(含凭据表)，锁超管(对齐 NestJS/Go #8)
    .route_layer(Extension(RouteMetadata {
      required_roles: Some(roles(&["admin"], Logical::Or)),
      ..Default::default()
    }));

  // 缓存监控
  let cache_query = Router::new()
    .route("/monitor/cache", get(mon_cache_handler::redis_info))
    .route("/monitor/cache/getNames", get(mon_cache_handler::get_names))
    .route(
      "/monitor/cache/getKeys/{cacheName}",
      get(mon_cache_handler::get_keys),
    )
    .route(
      "/monitor/cache/getValue/{cacheName}/{cacheKey}",
      get(mon_cache_handler::get_value),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:cache:list")),
      ..Default::default()
    }));
  let cache_remove = Router::new()
    .route(
      "/monitor/cache/clearCacheName/{cacheName}",
      delete(mon_cache_handler::clear_cache_name),
    )
    .route(
      "/monitor/cache/clearCacheKey/{cacheKey}",
      delete(mon_cache_handler::clear_cache_key),
    )
    .route(
      "/monitor/cache/clearCacheAll",
      delete(mon_cache_handler::clear_cache_all),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:cache:remove")),
      ..Default::default()
    }));

  // 仪表板：返回运维监控聚合(server/mysql/redis/进程)，属敏感面，需 monitor:dashboard:query（对齐 NestJS/Go）
  let dashboard_feed = mon_dashboard_stream::DashboardFeed::default();
  let dashboard_routes = Router::new()
    .route("/monitor/dashboard", get(mon_dashboard_handler::index))
    .route("/monitor/dashboard/stream", get(mon_dashboard_stream::stream))
    .layer(Extension(dashboard_feed.clone()))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:dashboard:query")),
      ..Default::default()
    }));

  let diagnostics_routes = Router::new()
    .route("/monitor/diagnostics/report", get(mon_diagnostics_handler::report))
    .route("/monitor/diagnostics/realtime", get(mon_diagnostics_handler::realtime))
    .route("/monitor/diagnostics/cpu-profile", get(mon_diagnostics_handler::cpu_profile))
    .route("/monitor/diagnostics/diag-key", get(mon_diagnostics_handler::get_diag_key))
    .route("/monitor/diagnostics/diag-key/regenerate", post(mon_diagnostics_handler::regenerate_diag_key))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:diagnostics:list")),
      required_roles: Some(roles(&["admin"], Logical::Or)),
      ..Default::default()
    }));

  // Worker 监控
  let worker_routes = Router::new()
    .route("/monitor/dashboard/worker-stream", get(mon_dashboard_stream::worker_stream))
    .route("/monitor/worker/list", get(mon_worker_handler::worker_list))
    .route(
      "/monitor/worker/metrics",
      get(mon_worker_handler::worker_metrics),
    )
    .route(
      "/monitor/worker/trends",
      get(mon_worker_handler::worker_trends),
    )

    .layer(Extension(dashboard_feed))
    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:resource:list")),
      ..Default::default()
    }));

  // 资源监控
  let resource_routes = Router::new()
    .route(
      "/monitor/resource/table-sizes",
      get(mon_resource_handler::table_sizes),
    )
    .route(
      "/monitor/resource/table-sizes/trend",
      get(mon_resource_handler::table_sizes_trend),
    )
    .route(
      "/monitor/resource/redis-memory",
      get(mon_resource_handler::redis_memory),
    )
    .route(
      "/monitor/resource/redis-memory/history",
      get(mon_resource_handler::redis_memory_history),
    )

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("monitor:resource:list")),
      ..Default::default()
    }));

  // 合并
  oper_log_query
    .merge(oper_log_remove)
    .merge(oper_log_export)
    .merge(login_log_query)
    .merge(login_log_remove)
    .merge(login_log_export)
    .merge(online_query)
    .merge(online_force)
    .merge(job_query)
    .merge(job_add)
    .merge(job_edit)
    .merge(job_remove)
    .merge(job_status)
    .merge(job_run)
    .merge(job_export)
    .merge(job_log_query)
    .merge(job_log_remove)
    .merge(job_log_export)
    .merge(cache_query)
    .merge(cache_remove)
    .merge(database_query)
    .merge(dashboard_routes)
    .merge(diagnostics_routes)
    .merge(worker_routes)
    .merge(resource_routes)
    .merge(go_memory_read)
    .merge(go_memory_write)
    .with_state(state)
}

pub fn public_routes(state: AppState) -> Router {
  Router::new()
    .route("/monitor/diag/index", get(mon_diagnostics_handler::diag_index))
    .route("/monitor/diag/realtime", get(mon_diagnostics_handler::diag_realtime))
    .route("/monitor/diag/report", get(mon_diagnostics_handler::diag_report))
    .route_layer(Extension(public()))
    .with_state(state)
}

pub mod api_observability;
pub mod frontend_observability;
