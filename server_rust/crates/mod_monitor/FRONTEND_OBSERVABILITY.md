# Browser performance collector (Rust)

The Rust compatibility backend implements the same native collector as Go/Nest. It does not proxy telemetry to another backend. Implementation is in `src/frontend_observability.rs`, `frontend_observability_store.rs` and `frontend_observability_rules.rs`.

- Public write-only endpoint: `POST /monitor/frontend/events`, bounded JSON body 64 KiB, 1–50 events, registered Origin/project, per-client rate cap. CORS preflight applies only to this endpoint. Proxy protocol/client headers are trusted only from loopback peers; other reverse proxies should register the public origin explicitly.
- Administrator session endpoints: config GET/PUT, summary/events/alerts GET. Existing `monitor:frontend:list` / `monitor:frontend:edit` permission guards apply; tenant ID must be zero before storage access. No administrator API keys.
- MySQL controls: `mon_frontend_config` single JSON row; durable issue state in `mon_frontend_alert`. Shared initialization DDL is managed by qadmin, not Rust startup DDL.
- ClickHouse: raw snapshots 30 days, native-dimensional hourly histograms and commit rows 180 days. Raw uses latest event version, histogram queries join the latest fully committed hour and never average percentiles. One-percent logarithmic bucket estimates retain page-size and application separation. HTTP failure counts exclude diagnostic-only cancelled/header snapshots.
- Shared Redis namespace: `qadmin:monitor:frontend:`. Revisions use Redis TIME milliseconds plus monotonic prior value. Dirty hours survive concurrent newer ingestion; failed hours back off, late data re-evaluates completed alert windows, notification state is idempotent. Cleanup removes only versions older than a captured committed revision and preserves in-flight newer data.
- Background maintenance runs every 10 seconds unless `DISABLE_CRON=true`, stops during shutdown, and logs bounded storage failures. Production browser silence is a shared SDK/frontend responsibility.

Windows checks:

```powershell
cargo check -p qadmin_app
cargo test -p qadmin_mod_monitor frontend_ --lib
```

The ignored `frontend_http_fixture` test is a loopback HTTP server for the repository's supervised three-runtime integration runner. It requires explicit `FRONTEND_FIXTURE_PORT`, task-owned loopback MySQL/Redis/ClickHouse environment variables, a MySQL database name containing `frontend` or `fixture`, and `DISABLE_CRON=true`. It does not create/rebuild existing databases. Fixture identities replace JWT login only; actual permission middleware and platform isolation remain active. The fixture-only maintenance endpoints do not exist in production builds. Integration evidence is retained by the parent runner in `.agent_tmp/`.
