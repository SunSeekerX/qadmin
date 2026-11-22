# Native Swift frontend observability

The Vapor backend implements the same collector contract as Go/Nest/Rust. It uses native SQLKit/MySQL, RediStack and Vapor's HTTP client for ClickHouse, never delegates service work to another backend/runtime.

`POST /monitor/frontend/events` accepts up to 50 JSON events / 64 KiB, validates project/Origin/fields, applies a rate bound, inserts raw snapshots and marks dirty hours using Redis TIME-based monotonic revisions. Dedicated CORS only applies to this public write-only endpoint. Config/summary/events/alerts require JWT session, platform tenant 0 and corresponding `monitor:frontend:list` / `monitor:frontend:edit` permissions.

Raw CH data uses 30-day TTL, native hourly histograms + commit rows 180 days. One-percent logarithmic bucket statistics retain app and page size; baseline/diagnostic populations are separate. Complete HTTP baseline samples provide the failure-rate denominator. Hour versions are committed only after all group rows are written. Failed hours back off; new dirty revisions survive stale workers. Late data re-evaluates alert windows; shared per-window state prevents duplicate durable alerts. Control rows use `mon_frontend_config` and `mon_frontend_alert` in existing MySQL.

Maintenance runs every 10 seconds unless `DISABLE_CRON=true`. Configure, register routes and lifecycle through existing Core entrypoints. Source rules and storage remain independent of the browser SDK.

## Isolated integration process

Set `APP_ENV=development`, `FRONTEND_FIXTURE_PORT=<random loopback port>`, `DISABLE_CRON=true`, explicit local `DB_*`, `REDIS_*`, `CLICKHOUSE_*` variables. Database name must contain `frontend` or `fixture`; existing/production data is not allowed. Fixture runtime skips unrelated worker/cron startup. `/api-swift/monitor/frontend/*` uses test Bearer identities (`fixture-admin`, `fixture-read`, `fixture-none`, `fixture-tenant`), but real permission/platform guards. `GET /fixture/ping` seeds only the fixture permission keys and reports readiness. POST `/fixture/maintain`, `/fixture/rebuild`, `/fixture/cleanup` exercise actual jobs. These endpoints are absent unless explicit local fixture mode passes its checks.

For the expressly authorized task container use `FRONTEND_FIXTURE_CONTAINER=true` and task-owned database ports on `host.docker.internal`; only this host and isolated database names are accepted. Docker publishes the app port on host loopback. Automatic maintenance validation sets `FRONTEND_FIXTURE_BACKGROUND=true` and `DISABLE_CRON=false`, registering the exact same frontend lifecycle as production while leaving unrelated background jobs disabled.

## Verification boundary

Use the native Windows Swift toolchain and existing Visual Studio C++/Windows SDK, with process-local PATH and SDKROOT. Keep build scratch under the repository `.agent_tmp/` so old Linux `.build` is not reused or changed. Successful `swiftc -frontend -parse` proves syntax only; dependency compilation and live HTTP/CH parity must be reported separately. Actual validation outcomes and any platform errors are retained by the task runner, not replaced with another backend's test results.

The current task's Windows full Vapor build encountered upstream BoringSSL/WinSDK macro conflicts. The user explicitly approved an isolated Linux build/validation exception for Swift only: source mounts remain read-only, dependency caches and binaries stay in a task-owned Docker volume. Swift 6.2 Jammy completed the actual Vapor application build; production validation/math sources compiled and executed 31 checks on both Windows and Linux, including the shared canonical-number fixture. Foundation's decimal-to-double double-rounding boundary was found by that fixture and fixed without truncating decimal thresholds. Complete HTTP/database results are recorded separately by the multi-runtime runner.
