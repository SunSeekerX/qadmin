use std::sync::Arc;

use axum::Router;
use axum::middleware::from_fn;
use axum::middleware::from_fn_with_state;
use tower_http::cors::CorsLayer;
use tower_http::limit::RequestBodyLimitLayer;
use axum::routing::get;

use qadmin_infra::app_state::AppState;
use qadmin_middleware::{
  content_decode::content_decode_middleware,
  data_scope::data_scope_middleware, demo_guard::demo_guard_middleware,
  error_handler::{method_not_allowed_to_not_found, not_found_handler, unprocessable_to_validation},
  jwt_auth::jwt_auth_middleware,
  i18n_middleware,
  operation_log::operation_log_middleware,
  permission_guard::permission_guard_middleware,
  repeat_submit::repeat_submit_middleware, request_log::request_log_middleware,
  role_guard::role_guard_middleware, throttle::throttle_middleware,
};
use qadmin_mod_base_tenant::middleware::{tenant_context_middleware, tenant_security_middleware};

pub async fn build_router(
  state: AppState,
  trend_sampler: Arc<qadmin_mod_monitor::mon_worker_service::TrendSampler>,
) -> (Router, Arc<qadmin_mod_biz_proxy_pool::proxy_pool_sync::ProxyPoolState>) {
  // 初始化代理池共享状态
  let proxy_pool = Arc::new(
    qadmin_mod_biz_proxy_pool::proxy_pool_sync::ProxyPoolState::new(
      state.redis.clone(),
      state.db.clone(),
      state.config.clickhouse.clone(),
    ),
  );
  proxy_pool.initialize().await;
  qadmin_mod_biz_proxy_pool::proxy_pool_sync::start_proxy_pool_timers(proxy_pool.clone(), state.config.app.disable_cron);
  qadmin_mod_biz_proxy_pool::proxy_pool_sync::start_config_subscriber(proxy_pool.clone(), state.redis.clone());

  // TLS 指纹配置版本同步（version key + 本地 L1 缓存 + 60s 轮询 + Pub/Sub 订阅）
  let tls_state = Arc::new(
    qadmin_mod_biz_proxy_pool::proxy_pool_sync::TlsProfileState::new(state.redis.clone(), state.db.clone()),
  );
  tls_state.initialize().await;
  qadmin_mod_biz_proxy_pool::proxy_pool_sync::start_tls_fp_sync_timer(tls_state.clone());
  qadmin_mod_biz_proxy_pool::proxy_pool_sync::start_tls_fp_subscriber(tls_state.clone(), state.redis.clone());

  // System 公开路由（login/logout/captcha，不经过 jwt_auth 守卫链）
  let system_public_routes = qadmin_mod_system::public_routes(state.clone())
    .merge(qadmin_mod_monitor::public_routes(state.clone()))
    .merge(qadmin_mod_monitor::api_observability::public_routes(state.clone()))
    .merge(qadmin_mod_monitor::frontend_observability::public_routes(state.clone()))
    .merge(qadmin_mod_biz_nav::public_routes(state.clone()))
    .merge(qadmin_mod_biz_isay::public_routes(state.clone()))
    .merge(qadmin_mod_base_tenant::public_routes(state.clone()))
    .merge(qadmin_mod_base_social::public_routes(state.clone()))
    // 租户上下文：覆盖 login 等公开路由，从 header tenant-id 建立 task_local 租户 store
    .layer(from_fn(tenant_context_middleware))
    .layer(from_fn_with_state(state.clone(), throttle_middleware))
    .layer(from_fn(request_log_middleware));

  // 管理后台 API 路由（经过完整守卫链）
  let admin_routes = Router::new()
    .merge(qadmin_mod_system::routes(state.clone()))
    .merge(qadmin_mod_monitor::routes(state.clone()))
    .merge(qadmin_mod_monitor::api_observability::routes(state.clone()))
    .merge(qadmin_mod_monitor::frontend_observability::routes(state.clone()))
    .merge(qadmin_mod_biz_nav::routes(state.clone()))
    .merge(qadmin_mod_biz_isay::routes(state.clone()))
    .merge(qadmin_mod_biz_proxy_pool::routes(state.clone(), proxy_pool.clone()))
    .merge(qadmin_mod_base_tenant::routes(state.clone()))
    .merge(qadmin_mod_base_gen::routes(state.clone()))
    .merge(qadmin_mod_base_sensitive_word::routes(state.clone()))
    .merge(qadmin_mod_base_mail::routes(state.clone()))
    .merge(qadmin_mod_base_api_log::routes(state.clone()))
    .merge(qadmin_mod_base_notify::routes(state.clone()))
    .merge(qadmin_mod_base_social::routes(state.clone()))
    .merge(qadmin_mod_base_sms::routes(state.clone()))
    .merge(qadmin_mod_base_file::routes(state.clone()))
    .layer(axum::Extension(trend_sampler))
    // 最内层（route_layer 确保在 route-level Extension 注入之后执行）
    .route_layer(from_fn_with_state(state.clone(), data_scope_middleware))
    .route_layer(from_fn_with_state(state.clone(), operation_log_middleware))
    // API 访问日志记录（jwt 之后，捕获 user_id；热路径 fire-and-forget）
    // Legacy API log queries remain available; new collection writes monitor tables.
    // 守卫链
    .route_layer(from_fn_with_state(state.clone(), permission_guard_middleware))
    .route_layer(from_fn_with_state(state.clone(), demo_guard_middleware))
    .route_layer(from_fn_with_state(state.clone(), repeat_submit_middleware))
    // 租户安全 Guard：jwt 之后（需 CurrentUser），校验/回填租户号
    .layer(from_fn_with_state(state.clone(), tenant_security_middleware))
    .layer(from_fn_with_state(state.clone(), role_guard_middleware))
    .layer(from_fn_with_state(state.clone(), jwt_auth_middleware))
    // 租户上下文：jwt 之前（最外层包裹），建立 task_local 租户 store 供下游回填/读取
    .layer(from_fn(tenant_context_middleware))
    .layer(from_fn_with_state(state.clone(), throttle_middleware))
    .layer(from_fn(request_log_middleware));

  let router = Router::new()
    // 根存活接口
    .route("/", get(|| async {
      axum::Json(serde_json::json!({
        "code": 200,
        "msg": "Ok",
        "data": { "serverTime": chrono::Utc::now().to_rfc3339() }
      }))
    }))
    .with_state(state.clone())
    // WebSocket 握手路径必须保留在根路径 /ws，和 NestJS 及共享前端一致
    .merge(qadmin_mod_base_websocket::routes(state.clone()))
    // System 公开路由（login/logout/captcha）必须在 admin_routes 之前
    .nest(&state.config.app.api_prefix, system_public_routes)
    .nest(&state.config.app.api_prefix, admin_routes)
    .fallback(not_found_handler)
    // i18n 语言协商：最外层包裹，按 Accept-Language + env 建立请求语言 task_local 上下文（对齐 NestJS I18nMiddleware）
    .layer(from_fn(i18n_middleware))
    // 内容编码解压（zstd/gzip/deflate）
    .layer(from_fn(content_decode_middleware))
    .layer(RequestBodyLimitLayer::new(50 * 1024 * 1024)) // 50MB
    .layer(CorsLayer::permissive().expose_headers([axum::http::HeaderName::from_static("x-request-id")]))
    // 最外层：把 Axum 默认的 422（JSON 反序列化失败）转为 400 + VALIDATION_FAILED
    .layer(from_fn(unprocessable_to_validation))
    // 最最外层：把 Axum 默认的 405（Method Not Allowed）转为 404 JSON，对齐 NestJS
    .layer(from_fn(method_not_allowed_to_not_found))
    .layer(from_fn(qadmin_mod_monitor::api_observability::capture))
    .layer(from_fn(qadmin_mod_monitor::frontend_observability::cors));

  (router, proxy_pool)
}
