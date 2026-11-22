# Python frontend performance collector

The implementation is native FastAPI, SQLAlchemy, Redis and ClickHouse HTTP. It does not proxy another runtime. Public ingestion is bounded to 50 events / 64 KiB and registered browser origins. Reads and configuration require an actual platform tenant 0 account and the matching list/edit permission, even if a tenant user has wildcard permissions. An authorized platform read-only role does not need an additional `admin` role.

Raw/latest-event, histogram hour snapshots and latest-hour commits share the Go/Nest/Rust tables and Redis schema. Defaults: 30-day raw, 180-day hourly, 1% logarithmic buckets, baseline-only percentiles, failed-hour backoff, epoch-based versions, late-arrival alert evaluation and persistent MySQL alert status. Canonical DDL remains in `server_data/shared`, not this directory.

Windows validation:

```powershell
uv sync --python C:/Users/ssx/AppData/Local/Programs/Python/Python312/python.exe
.venv/Scripts/python.exe -m unittest discover -s tests -p test_frontend.py -v
```

Eleven deterministic tests cover shared wire defaults and optional nulls, required types, configuration, origins, query limits, shared histogram and canonical-number/signature fixtures, published alert-round deduplication, failed-hour progress, native aggregate SQL, disabled background maintenance and real ASGI CORS/media/chunked-body/tenant guards. Tests do not connect to the placeholder stores. `uv.lock` was generated with the existing Windows uv tool; no Linux environment or dependencies were installed.

`tests/frontend_fixture.py` is for the repository's isolated multi-runtime store runner only. It refuses a non-loopback database or a database not named `frontend_fixture_*`. Provide `DB_*`, `REDIS_*`, `CLICKHOUSE_*` and `FRONTEND_FIXTURE_PORT`. It exposes the real controller/service at `/monitor/frontend/*` plus `/fixture/ready` and `/fixture/maintain`; fixture bearer identities replace JWT parsing, but actual permission and tenant checks still execute. The same frontend maintenance startup/shutdown as production runs automatically when `DISABLE_CRON=false`, with no application-wide jobs or business data migrations. Run it under the shared Windows process supervisor; the parent runner owns store cleanup. This does not prove production deployment or the full real login chain.
