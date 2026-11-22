//! Explicit opt-in loopback HTTP fixture for the shared three-runtime database runner.
use super::*;

#[tokio::test]
#[ignore = "requires task-owned local MySQL/Redis/ClickHouse; run the integration supervisor"]
async fn frontend_http_fixture() {
  let config = qadmin_core::config::AppConfig::from_env();
  assert!(
    config.db.host == "127.0.0.1"
      && (config.db.database.contains("frontend") || config.db.database.contains("fixture")),
    "fixture must use isolated local storage"
  );
  assert!(config.redis.host == "127.0.0.1");
  let port = std::env::var("FRONTEND_FIXTURE_PORT")
    .expect("explicit random fixture port")
    .parse::<u16>()
    .unwrap();
  let db = qadmin_infra::db::init_db(&config.db, 3).await.unwrap();
  let redis_pool = qadmin_infra::cache::init_redis(&config.redis)
    .await
    .unwrap();
  let state = AppState {
    db: db.clone(),
    db_admin: db.clone(),
    db_client: db.clone(),
    db_cron: db,
    redis: redis_pool,
    config: Arc::new(config),
    effective_pool_sizes: qadmin_infra::app_state::EffectivePoolSizes {
      default: 3,
      admin: 3,
      client: 3,
      cron: 3,
    },
  };
  for (id, permissions) in [
    (
      99001,
      vec!["monitor:frontend:list", "monitor:frontend:edit"],
    ),
    (99002, vec!["monitor:frontend:list"]),
    (99003, vec![]),
    (
      99004,
      vec!["monitor:frontend:list", "monitor:frontend:edit"],
    ),
  ] {
    state
      .redis
      .set::<(), _, _>(
        qadmin_core::redis_keys::admin_permissions(id),
        serde_json::to_string(&permissions).unwrap(),
        None,
        None,
        false,
      )
      .await
      .unwrap();
  }
  initialize(state.clone()).await;
  let protected = routes(state.clone())
    .layer(axum::middleware::from_fn_with_state(
      state.clone(),
      qadmin_middleware::permission_guard::permission_guard_middleware,
    ))
    .layer(axum::middleware::from_fn(
      |mut req: Request, next: Next| async move {
        let (id, tenant) = match header(req.headers(), "authorization") {
          "Bearer fixture-admin" => (99001, 0),
          "Bearer fixture-read" => (99002, 0),
          "Bearer fixture-tenant" => (99004, 2),
          _ => (99003, 0),
        };
        req.extensions_mut().insert(CurrentUser {
          user_id: id,
          tenant_id: tenant,
        });
        next.run(req).await
      },
    ));
  let router = Router::new()
    .nest("/api-rust", public_routes(state.clone()).merge(protected))
    .route(
      "/fixture/ping",
      get(|| async { Json(json!({"ready":true})) }),
    )
    .route(
      "/fixture/maintain",
      post(|| async {
        maintain(runtime()?).await?;
        Ok::<_, AppError>(Json(json!({"code":200,"data":true})))
      }),
    )
    .route(
      "/fixture/rebuild",
      post(|| async {
        rebuild(runtime()?).await?;
        Ok::<_, AppError>(Json(json!({"code":200,"data":true})))
      }),
    )
    .route(
      "/fixture/cleanup",
      post(|| async {
        cleanup(runtime()?).await?;
        Ok::<_, AppError>(Json(json!({"code":200,"data":true})))
      }),
    )
    .layer(axum::middleware::from_fn(cors));
  let listener = tokio::net::TcpListener::bind(("127.0.0.1", port))
    .await
    .unwrap();
  println!("FRONTEND_RUST_FIXTURE_READY http://127.0.0.1:{port}/api-rust");
  axum::serve(
    listener,
    router.into_make_service_with_connect_info::<std::net::SocketAddr>(),
  )
  .with_graceful_shutdown(async { tokio::time::sleep(Duration::from_secs(600)).await })
  .await
  .unwrap();
  shutdown().await;
}
