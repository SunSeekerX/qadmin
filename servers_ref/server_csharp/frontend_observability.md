# Native C# frontend observability

The six `/api-cs/monitor/frontend` endpoints use this process's SqlSugar, StackExchange.Redis and shared ClickHouse HTTP client. They do not forward to another backend or start a helper runtime.

- Public POST `events`: 64 KiB physical body limit, maximum 50 validated events, registered origins and a bounded per-IP receiver rate. OPTIONS is handled before the ordinary CORS policy. Only a loopback reverse proxy may supply the HTTPS forwarded protocol.
- Authenticated GET/PUT `config`, GET `summary`, GET `events`, GET `alerts`: existing session and permission filter plus an explicit platform tenant-0 check. A tenant with wildcard permissions still cannot access this monitor.
- `FrontendObservabilityService` is registered as a singleton hosted service. Unless the existing `App.DisableCron` switch is set, it performs bounded maintenance every 10 seconds. It shares qadmin Redis lease/dirty/revision/alert identities with the other native runtimes.
- Raw CH samples retain 30 days; committed hourly histograms retain 180 days. The service implements 1% histogram merging, latest metric snapshots, HTTP 200/error-phase failures, pending-hour backoff, epoch-based revision recovery, commit fencing and safe obsolete-revision cleanup.
- Configuration and current breach/recovery records use `mon_frontend_config` and `mon_frontend_alert` from the shared initialization SQL. There are no C# startup schema writes or new migration files.

Use Windows .NET SDK 10 to build. The implementation was compiled with the already available SDK 10.0.403, not a Linux or container toolchain. Dependency-free input-contract checks run without starting the application or contacting databases:

```powershell
dotnet build --no-restore
dotnet bin/Debug/net10.0/qadmin_server.dll --frontend-self-test
```

The shared isolated database runner can launch `--frontend-fixture`. That branch refuses non-loopback endpoints or a MySQL database not named `frontend_fixture_*`; it substitutes test session identity while retaining the actual controller, permission filter and platform check. `FRONTEND_FIXTURE_BACKGROUND=1` enables the real hosted maintenance service for automatic-collection checks; otherwise explicit `/api-cs/fixture/maintain` provides deterministic test scheduling. None of these fixture endpoints is registered by normal startup.

Compiler success and local fixture results do not prove production deployment or real login/JWT verification. Preserve the shared collector contract and test fixtures when changing this backend.
